#include "spectrum.h"
#include "spectrum_tables.h"
#include "ili9488.h"
#include "fonts.h"
#include "iq.h"
#include "ui.h"
#include "ssb_rx.h"
#include "ssb_tx.h"

#define W        ILI9488_WIDTH
#define HEADER   32                                // text rows above the spectrum: frequency, mode, step
#define SCALE    16                                // frequency scale under the spectrum (kHz from the LO)
#define SPEC_ROWS (SPECTRUM_HEIGHT - HEADER - SCALE) // 112, a multiple of STRIPE
#define WF_TOP   SPECTRUM_HEIGHT
#define WF_ROWS  (ILI9488_HEIGHT - SPECTRUM_HEIGHT)
#define STRIPE   4 // spectrum rows per DMA transfer

// Levels are log2(power) in 1/16 steps (q4): 1 dB = 16 / 3.0103 = 5.3 q4
#define DB_Q4(db)       ((db) * 16 * 100 / 301)
#define SPECTRUM_RANGE  DB_Q4(70)  // dB from the bottom to the top of the spectrum: 112 rows, 10 dB = 16 rows
#define DB_STEP_ROWS    16         // the dB grid: a line every 10 dB
#define WATERFALL_RANGE DB_Q4(40)  // dB from black to white in the waterfall
#define FLOOR_BELOW     DB_Q4(10)  // the bottom edge sits this far below the average bin (noise floor)

static enum { IDLE, HEADER_DRAW, WINDOW, FFT, LEVELS, SPECTRUM, WATERFALL, SCROLL } state = IDLE;

/*
 * Four spans. Wide: the ADC I/Q itself, 64 kHz around the LO, FFT_N points (250 Hz bins). Mid: the same ADC
 * I/Q, the last FFT_LONG_N samples (128 ms, 7.8 Hz bins), of which +-MID_HZ around the LO are shown;
 * Mid8: the same, +-MID8_HZ.
 * Narrow: the 8 kHz baseband the SSB demodulator makes anyway (spectrum_baseband()), FFT_NARROW_N points
 * (7.8 Hz bins), of which +-NARROW_HZ are shown (the baseband's decimation filter passes 3 kHz, stops from 5 kHz).
 */
#define ADC_RATE      64000
#define MID_HZ        16000
#define MID_BINS      (2 * MID_HZ * FFT_LONG_N / ADC_RATE)          // 2048: half the FFT
#define MID8_HZ       8000
#define MID8_BINS     (2 * MID8_HZ * FFT_LONG_N / ADC_RATE)         // 1024
#define NARROW_RATE   8000
#define NARROW_HZ     3000
#define NARROW_BINS   (2 * NARROW_HZ * FFT_NARROW_N / NARROW_RATE) // 768
#define NARROW_HOP    (FFT_NARROW_N / 2)                       // a frame every 512 samples (64 ms): 50 % overlap
#define MAX_BINS      MID_BINS

// 64 KB: the whole DTCM (CPU only, zero wait states; not zeroed at start-up, every frame fills it first)
__attribute__((section(".dtcmram_bss"))) static int32_t re[FFT_LONG_N], im[FFT_LONG_N];
static uint16_t bin_level[MAX_BINS]; // smoothed q4 level per shown bin, in display order (left to right)

static uint8_t span = SPECTRUM_SPAN_DEFAULT, span_shown = 0xFF; // span_shown: what the screen is set up for
static int fft_n = FFT_N, fft_log2n = FFT_LOG2N, n_bins = FFT_N;

static int16_t bb_i[FFT_NARROW_N], bb_q[FFT_NARROW_N]; // baseband ring
static int bb_pos, bb_new;
static int16_t mid_i[FFT_LONG_N], mid_q[FFT_LONG_N]; // mid spans: ring of the last ADC samples
static int mid_pos, mid_fill;
static int win_start, win_k;   // WINDOW: the frame's oldest sample in the ring, next sample to window
static int32_t win_si, win_sq; // WINDOW: the frame's sums of I and Q
static uint8_t column_height[W];
static uint8_t stripe[STRIPE * W / 2]; // RGB111: 2 pixels per byte
static uint8_t wf_row[W * 3];          // RGB666
static int32_t floor_q4 = DB_Q4(80);

static spectrum_smoothing_t smoothing = {SPECTRUM_RISE_SHIFT, SPECTRUM_FALL_SHIFT, SPECTRUM_SMOOTH_BINS};

static int capture_count, fft_stage, fft_t, stripe_y; // fft_t: next butterfly of the stage

/* ---- Header: frequency, mode and tuning step, redrawn (in stripes, 3-bit colour) only when they change ---- */

typedef struct {
    char text[12];
    const FontDef *font;
    int16_t x, y;
    uint8_t color;
} label_t;

static label_t labels[4];
static uint32_t shown_freq = 0xFFFFFFFF;
static uint8_t shown_mode = 0xFF;
static const char *shown_step;
static uint16_t shown_volume;
static uint8_t shown_mic, shown_sideband = 0xFF;

// "dd.ddd.ddd", leading zero of the MHz part blanked; 11 chars at 100 MHz
static void format_frequency(uint32_t f, char *s) {
    uint32_t mhz = f / 1000000, khz = f / 1000 % 1000, hz = f % 1000;
    int i = 0;
    if (mhz >= 100) s[i++] = '0' + mhz / 100;
    s[i++] = mhz >= 10 ? '0' + mhz / 10 % 10 : ' ';
    s[i++] = '0' + mhz % 10;
    s[i++] = '.';
    s[i++] = '0' + khz / 100;
    s[i++] = '0' + khz / 10 % 10;
    s[i++] = '0' + khz % 10;
    s[i++] = '.';
    s[i++] = '0' + hz / 100;
    s[i++] = '0' + hz / 10 % 10;
    s[i++] = '0' + hz % 10;
    s[i] = 0;
}

static int header_changed(void) {
    return ui_get_frequency() != shown_freq || iq_get_ptt() != shown_mode || ui_get_step_name() != shown_step ||
           ssb_rx_get_volume() != shown_volume || ssb_tx_get_gain() != shown_mic || // shown in the Vol / Mic entries
           iq_get_sideband() != shown_sideband;
}

static void build_header(void) {
    static const char *const mode_text[] = {"RX", "TX", "DX"};
    static const uint8_t mode_color[] = {C3_GREEN, C3_RED, C3_YELLOW};
    shown_freq = ui_get_frequency();
    shown_mode = iq_get_ptt();
    shown_step = ui_get_step_name();
    shown_volume = ssb_rx_get_volume();
    shown_mic = ssb_tx_get_gain();
    shown_sideband = iq_get_sideband();

    format_frequency(shown_freq, labels[0].text);
    labels[0].font = &Font_16x26; labels[0].x = 2;   labels[0].y = 3;  labels[0].color = C3_WHITE;
    labels[1].text[0] = mode_text[shown_mode][0]; labels[1].text[1] = mode_text[shown_mode][1]; labels[1].text[2] = 0;
    labels[1].font = &Font_11x18; labels[1].x = 196; labels[1].y = 7;  labels[1].color = mode_color[shown_mode];
    int i = 0;
    for (const char *p = shown_step; *p && i < 11; p++) labels[2].text[i++] = *p;
    labels[2].text[i] = 0;
    labels[2].font = &Font_7x10;  labels[2].x = 236; labels[2].y = 11; labels[2].color = C3_CYAN;
    static const char *const sb_text[] = {"USB", "LSB", "AM"};
    const char *sb = sb_text[shown_sideband];
    for (i = 0; sb[i]; i++) labels[3].text[i] = sb[i];
    labels[3].text[i] = 0;
    labels[3].font = &Font_7x10;  labels[3].x = 236; labels[3].y = 21; labels[3].color = C3_WHITE;
}

static void put_pixel(uint8_t *row, int x, uint8_t color) {
    if (x < 0 || x >= W) return;
    uint8_t *b = &row[x / 2];
    *b = (x & 1) ? (uint8_t)((*b & 0x38) | color) : (uint8_t)((*b & 0x07) | color << 3);
}

// Draws row fy of a text whose top-left corner is at (x, row's y - fy); rows outside the font are skipped
static void text_row(uint8_t *row, int fy, const FontDef *font, const char *text, int x, uint8_t color) {
    if (fy < 0 || fy >= font->FontHeight) return;
    for (const char *c = text; *c; c++, x += font->FontWidth) {
        uint16_t bits = font->data[(*c - 32) * font->FontHeight + fy];
        for (int fx = 0; bits && fx < font->FontWidth; fx++, bits <<= 1) {
            if (bits & 0x8000) put_pixel(row, x + fx, color);
        }
    }
}

static int text_width(const FontDef *font, const char *text) {
    int n = 0;
    while (text[n]) n++;
    return n * font->FontWidth;
}

static void fill_header_stripe(int y0) {
    uint8_t *row = stripe;
    for (int y = y0; y < y0 + STRIPE; y++, row += W / 2) {
        uint8_t bg = y == HEADER - 1 ? (C3_BLUE << 3 | C3_BLUE) : 0; // thin line under the header
        for (int i = 0; i < W / 2; i++) row[i] = bg;
        for (int l = 0; l < 4; l++) {
            text_row(row, y - labels[l].y, labels[l].font, labels[l].text, labels[l].x, labels[l].color);
        }
    }
}
static uint16_t wf_line = WF_TOP; // GRAM line currently shown at the top of the waterfall

/*
 * Scales. Vertical grid (wide: every 8 kHz, narrow: every 1 kHz), labelled in kHz from the LO in the SCALE
 * rows under the spectrum. Horizontal grid every 10 dB, labelled on the left in dB above the noise floor (the
 * average bin, which compute_levels() keeps FLOOR_BELOW over the bottom edge, so it sits on a grid line: 0).
 */
#define DB_LABEL    C3_CYAN  // columns don't paint over pixels of this colour: the dB labels stay readable
#define FLOOR_ROWS  (SPEC_ROWS * 10 / 70) // FLOOR_BELOW in rows: 16

typedef struct {
    int32_t lo_hz, hi_hz; // left and right edge, from the LO
    int32_t grid_hz, tick_hz;
} span_scale_t;

static span_scale_t scale;
static uint8_t is_grid[W];
static int lo_x;

static int x_of(int32_t hz) {
    int x = (int)((hz - scale.lo_hz) * W / (scale.hi_hz - scale.lo_hz));
    return x < 0 ? 0 : (x >= W ? W - 1 : x);
}

static void set_scale(void) {
    if (span == SPECTRUM_SPAN_WIDE) {
        scale = (span_scale_t){-ADC_RATE / 2, ADC_RATE / 2, 8000, 4000};
    } else if (span == SPECTRUM_SPAN_MID) {
        scale = (span_scale_t){-MID_HZ, MID_HZ, 4000, 1000};
    } else if (span == SPECTRUM_SPAN_MID8) {
        scale = (span_scale_t){-MID8_HZ, MID8_HZ, 2000, 500};
    } else {
        scale = (span_scale_t){-NARROW_HZ, NARROW_HZ, 1000, 500};
    }
    for (int x = 0; x < W; x++) is_grid[x] = 0;
    for (int32_t f = scale.lo_hz; f <= scale.hi_hz; f += scale.grid_hz) is_grid[x_of(f)] = 1;
    lo_x = x_of(0);
}

static uint8_t background[SPEC_ROWS][W / 2]; // grid, LO line and dB labels: each frame starts from a copy
static uint8_t tallest;

static uint8_t background_pixel(int y, int x) {
    int from_bottom = SPEC_ROWS - y;
    if (x == lo_x) return C3_RED;                                                       // LO
    if (from_bottom % DB_STEP_ROWS == 0 && (x & 3) == 0) return C3_BLUE;                // dB grid, dotted
    if ((y & 3) == 0 && is_grid[x]) return C3_BLUE;                                     // frequency grid, dotted
    return C3_BLACK;
}

static void build_backgrounds(void) {
    for (int y = 0; y < SPEC_ROWS; y++) {
        uint8_t *row = background[y];
        for (int x = 0; x < W; x += 2) {
            row[x / 2] = (uint8_t)(background_pixel(y, x) << 3 | background_pixel(y, x + 1));
        }
        // Label each dB line just under it, at the left edge
        for (int line = 0; line < SPEC_ROWS; line += DB_STEP_ROWS) {
            int db = (SPEC_ROWS - line - FLOOR_ROWS) / DB_STEP_ROWS * 10;
            char t[4];
            int n = 0;
            if (db < 0) continue;
            if (db >= 10) t[n++] = (char)('0' + db / 10 % 10);
            t[n++] = '0';
            t[n] = 0;
            text_row(row, y - (line + 2), &Font_7x10, t, 2, DB_LABEL);
        }
    }
}

// kHz from the LO: "-24", "+8", "0" (signed when the LO is in the middle); "1.5" for a half kHz
static void format_khz(int32_t hz, char *t) {
    int n = 0;
    int32_t a = hz < 0 ? -hz : hz;
    if (hz < 0) t[n++] = '-';
    else if (hz > 0 && scale.lo_hz < 0) t[n++] = '+';
    if (a / 1000 >= 10) t[n++] = (char)('0' + a / 10000);
    t[n++] = (char)('0' + a / 1000 % 10);
    if (a % 1000) {
        t[n++] = '.';
        t[n++] = (char)('0' + a / 100 % 10);
    }
    t[n] = 0;
}

// The frequency scale under the spectrum: drawn when the span is set up (it doesn't change otherwise), blocking
static void draw_scale(void) {
    ili9488_set_format(ILI9488_RGB111);
    ili9488_set_window(0, HEADER + SPEC_ROWS, W - 1, SPECTRUM_HEIGHT - 1);
    for (int y0 = 0; y0 < SCALE; y0 += STRIPE) {
        uint8_t *row = stripe;
        for (int y = y0; y < y0 + STRIPE; y++, row += W / 2) {
            for (int i = 0; i < W / 2; i++) row[i] = 0;
            for (int32_t f = scale.lo_hz; f <= scale.hi_hz; f += scale.tick_hz) {
                int x = x_of(f);
                int major = (f - scale.lo_hz) % scale.grid_hz == 0;
                if (y < (major ? 4 : 2)) put_pixel(row, x, f == 0 ? C3_RED : C3_WHITE); // ticks
                if (!major || f == scale.lo_hz || f == scale.hi_hz) continue;
                char t[8];
                format_khz(f, t);
                text_row(row, y - 5, &Font_7x10, t, x - text_width(&Font_7x10, t) / 2, f == 0 ? C3_RED : C3_WHITE);
            }
            text_row(row, y - 5, &Font_7x10, "kHz", W - 1 - text_width(&Font_7x10, "kHz"), C3_CYAN);
        }
        ili9488_write(stripe, sizeof(stripe));
    }
}

// Switch the screen and the FFT to the selected span; only between frames (state IDLE)
static void apply_span(void) {
    span_shown = span;
    if (span == SPECTRUM_SPAN_WIDE) {
        fft_n = FFT_N; fft_log2n = FFT_LOG2N; n_bins = FFT_N;
    } else if (span == SPECTRUM_SPAN_MID || span == SPECTRUM_SPAN_MID8) {
        fft_n = FFT_LONG_N; fft_log2n = FFT_LONG_LOG2N;
        n_bins = span == SPECTRUM_SPAN_MID ? MID_BINS : MID8_BINS;
        mid_fill = 0;
    } else {
        fft_n = FFT_NARROW_N; fft_log2n = FFT_NARROW_LOG2N; n_bins = NARROW_BINS;
        bb_new = 0;
    }
    for (int b = 0; b < MAX_BINS; b++) bin_level[b] = (uint16_t)floor_q4;
    set_scale();
    build_backgrounds();
    draw_scale();
}

void spectrum_set_span(uint8_t s) {
    if (s <= SPECTRUM_SPAN_MID8) span = s; // an unknown span keeps the current one
}

uint8_t spectrum_get_span(void) {
    return span;
}

void spectrum_set_smoothing(spectrum_smoothing_t s) {
    smoothing.rise_shift = s.rise_shift > SPECTRUM_SHIFT_MAX ? SPECTRUM_SHIFT_MAX : s.rise_shift;
    smoothing.fall_shift = s.fall_shift > SPECTRUM_SHIFT_MAX ? SPECTRUM_SHIFT_MAX : s.fall_shift;
    smoothing.smooth_bins = s.smooth_bins ? 1 : 0;
}

spectrum_smoothing_t spectrum_get_smoothing(void) {
    return smoothing;
}

void spectrum_init(void) {
    ili9488_fill_rect(0, 0, ILI9488_WIDTH, ILI9488_HEIGHT, 0, 0, 0);
#if !ILI9488_LANDSCAPE
    // Vertical scroll: top SPECTRUM_HEIGHT lines fixed, the rest scrolls (VSCRDEF), starting at WF_TOP (VSCRSADD)
    uint8_t def[] = {0, WF_TOP, WF_ROWS >> 8, WF_ROWS & 0xFF, 0, 0};
    ili9488_command(0x33, def, sizeof(def));
    uint8_t start[] = {WF_TOP >> 8, WF_TOP & 0xFF};
    ili9488_command(0x37, start, sizeof(start));
#endif
    apply_span();
}

// Windowed samples go straight to their bit-reversed slots, so the in-place FFT needs no reorder pass
volatile uint8_t spectrum_debug_pause;

/*
 * DC_NOTE: every frame has its mean I and Q taken off before the window. The ADC offset and the LO leaking
 * through the mixer would otherwise stand as a tall peak at the LO (0 Hz) that hides signals right next to it;
 * taking it off before the window removes it whole instead of leaving the window's skirt around 0 Hz. Exactly:
 * sample x N - sum, not sample - (sum / N), since a mean rounded to a whole LSB leaves up to 1 LSB of DC, and
 * the FFT adds that up coherently over the frame: ~25 dB over the noise in an 8192-point bin.
 */

// Mid spans: FFT_LONG_N samples are 16 ADC blocks. Every block goes into a ring (own buffers: the demodulator keeps
// feeding the baseband ring while audio plays, whatever the span); a frame takes the last FFT_LONG_N samples every
// SPECTRUM_CAPTURE_EVERY blocks, so frames overlap and come as often as in the wide span
static void capture_mid(const uint32_t *adc, int n) {
    for (int i = 0; i < n; i++) {
        mid_i[mid_pos] = (int16_t)((int32_t)(adc[i] & 0xFFFF) - 2048);
        mid_q[mid_pos] = (int16_t)((int32_t)(adc[i] >> 16) - 2048);
        mid_pos = (mid_pos + 1) & (FFT_LONG_N - 1);
    }
    if (mid_fill < FFT_LONG_N) mid_fill += n;
    if (++capture_count < SPECTRUM_CAPTURE_EVERY || mid_fill < FFT_LONG_N || state != IDLE || spectrum_debug_pause) {
        return;
    }
    capture_count = 0;
    win_si = win_sq = 0;
    for (int k = 0; k < FFT_LONG_N; k++) {
        win_si += mid_i[k];
        win_sq += mid_q[k];
    }
    win_start = mid_pos; // oldest sample
    win_k = 0;
    state = WINDOW; // windowed in chunks from spectrum_poll(), oldest first: see window_mid_chunk()
}

/*
 * Window WIN_CHUNK samples of the mid-span frame into re/im. Spread over several main-loop passes so the audio
 * isn't held up (the whole frame takes ~0.5 ms). The ring keeps filling meanwhile, but each ADC block (512)
 * overwrites only samples older than the ones already windowed, since the first chunk takes the oldest 2048.
 */
#define WIN_CHUNK 2048
static void window_mid_chunk(void) {
    for (int k = win_k; k < win_k + WIN_CHUNK; k++) {
        int j = (win_start + k) & (FFT_LONG_N - 1);
        int64_t w = fft_window_long[k];
        // (sample - mean) x N, exact (see DC_NOTE); 12-bit x Q15 -> 18 bits: room for x8192 growth
        re[fft_bitrev[k]] = (int32_t)(((mid_i[j] * FFT_LONG_N - win_si) * w) >> (9 + FFT_LONG_LOG2N));
        im[fft_bitrev[k]] = (int32_t)(((mid_q[j] * FFT_LONG_N - win_sq) * w) >> (9 + FFT_LONG_LOG2N));
    }
    win_k += WIN_CHUNK;
}

void spectrum_capture(const uint32_t *adc, int n) {
    if (span_shown == SPECTRUM_SPAN_MID || span_shown == SPECTRUM_SPAN_MID8) {
        capture_mid(adc, n);
        return;
    }
    if (span_shown != SPECTRUM_SPAN_WIDE || state != IDLE || spectrum_debug_pause || n < FFT_N ||
        ++capture_count < SPECTRUM_CAPTURE_EVERY) {
        return;
    }
    capture_count = 0;
    int32_t sum_i = 0, sum_q = 0;
    for (int i = 0; i < FFT_N; i++) {
        sum_i += (int32_t)(adc[i] & 0xFFFF);
        sum_q += (int32_t)(adc[i] >> 16);
    }
    for (int i = 0; i < FFT_N; i++) {
        int64_t w = fft_window[i];
        // (sample - mean) x N, exact (see DC_NOTE)
        int32_t si = (int32_t)(adc[i] & 0xFFFF) * FFT_N - sum_i;
        int32_t sq = (int32_t)(adc[i] >> 16) * FFT_N - sum_q;
        int k = fft_bitrev[i] >> (FFT_LONG_LOG2N - FFT_LOG2N); // 8-bit reversal from the 13-bit table
        re[k] = (int32_t)((si * w) >> (7 + FFT_LOG2N)); // 12-bit x Q15 -> ~20 bits: room for x256 growth
        im[k] = (int32_t)((sq * w) >> (7 + FFT_LOG2N));
    }
    fft_stage = 0;
    fft_t = 0;
    state = FFT;
}

void spectrum_baseband(int16_t i, int16_t q) {
    bb_i[bb_pos] = i;
    bb_q[bb_pos] = q;
    bb_pos = (bb_pos + 1) & (FFT_NARROW_N - 1);
    if (span_shown != SPECTRUM_SPAN_NARROW || ++bb_new < NARROW_HOP || state != IDLE || spectrum_debug_pause) {
        return;
    }
    bb_new = 0;
    // The ring holds the last FFT_NARROW_N samples, oldest at bb_pos
    int32_t si = 0, sq = 0;
    for (int k = 0; k < FFT_NARROW_N; k++) {
        si += bb_i[k];
        sq += bb_q[k];
    }
    for (int k = 0; k < FFT_NARROW_N; k++) {
        int j = (bb_pos + k) & (FFT_NARROW_N - 1);
        int32_t w = fft_window_narrow[k];
        int r = fft_bitrev[k] >> (FFT_LONG_LOG2N - FFT_NARROW_LOG2N); // 10-bit reversal from the 13-bit table
        // (sample - mean) x N, exact (see DC_NOTE); 16-bit x Q15 -> 20 bits: room for x1024 growth
        re[r] = (int32_t)(((int64_t)(bb_i[j] * FFT_NARROW_N - si) * w) >> (11 + FFT_NARROW_LOG2N));
        im[r] = (int32_t)(((int64_t)(bb_q[j] * FFT_NARROW_N - sq) * w) >> (11 + FFT_NARROW_LOG2N));
    }
    fft_stage = 0;
    fft_t = 0;
    state = FFT;
}

// Part of one radix-2 decimation-in-time stage: butterflies from..from+FFT_CHUNK-1 of the stage's fft_n / 2, so
// one call stays short (~0.15 ms) next to the audio work in the main loop
#define FFT_CHUNK 1024
static void fft_run_part(int s, int from) {
    int half = 1 << s, step = FFT_LONG_N / (2 * half); // the twiddle table is for FFT_LONG_N
    int to = from + FFT_CHUNK < fft_n / 2 ? from + FFT_CHUNK : fft_n / 2;
    for (int t = from; t < to; t++) {
        int j = t & (half - 1);
        int a = ((t >> s) << (s + 1)) | j, b = a + half; // butterfly t: group t / half, offset j
        int32_t wr = fft_cos[j * step], wi = -fft_sin[j * step];
        int32_t tr = (int32_t)(((int64_t)re[b] * wr - (int64_t)im[b] * wi) >> 15);
        int32_t ti = (int32_t)(((int64_t)re[b] * wi + (int64_t)im[b] * wr) >> 15);
        re[b] = re[a] - tr;
        im[b] = im[a] - ti;
        re[a] += tr;
        im[a] += ti;
    }
}

// log2 in 1/16 steps (q4), linear between powers of two
static uint16_t log2_q4(uint64_t p) {
    if (p == 0) {
        return 0;
    }
    int msb = 63 - __builtin_clzll(p);
    uint32_t frac = msb >= 4 ? (uint32_t)(p >> (msb - 4)) & 15 : (uint32_t)(p << (4 - msb)) & 15;
    return (uint16_t)(msb * 16 + frac);
}

// Level of bin b, optionally averaged with its neighbours (1-2-1)
static int32_t smoothed_bin(int b) {
    if (!smoothing.smooth_bins) {
        return bin_level[b];
    }
    int32_t l = bin_level[b > 0 ? b - 1 : b], r = bin_level[b < n_bins - 1 ? b + 1 : b];
    return (l + 2 * bin_level[b] + r) / 4;
}

static void compute_levels(void) {
    int32_t sum = 0;
    for (int b = 0; b < n_bins; b++) {
        int k;
        if (span_shown == SPECTRUM_SPAN_WIDE) k = (b + FFT_N / 2) & (FFT_N - 1); // fftshift: negative on the left
        else k = (b - n_bins / 2) & (fft_n - 1);                                  // -MID_HZ/-NARROW_HZ .. +
        uint64_t p = (uint64_t)((int64_t)re[k] * re[k]) + (uint64_t)((int64_t)im[k] * im[k]);
        int32_t level = log2_q4(p);
        int32_t delta = level - (int32_t)bin_level[b];
        bin_level[b] += delta / (1 << (delta > 0 ? smoothing.rise_shift : smoothing.fall_shift)); // fast up, slow down
        sum += bin_level[b];
    }
    int32_t target = sum / n_bins - FLOOR_BELOW; // most bins are noise: track it so no level setup is needed
    floor_q4 += (target - floor_q4) / 8;

    tallest = 0;
    for (int x = 0; x < W; x++) {
        int32_t v;
        if (n_bins > W) {
            // More bins than columns (768..2048 -> 320): the strongest bin of the column, so a narrow carrier
            // between two sampled points isn't lost
            int b0 = x * n_bins / W, b1 = (x + 1) * n_bins / W;
            v = smoothed_bin(b0);
            for (int b = b0 + 1; b < b1; b++) {
                int32_t l = smoothed_bin(b);
                if (l > v) v = l;
            }
            v -= floor_q4;
        } else {
            // Columns sit between bins (256 -> 320): interpolate instead of repeating a bin as a step
            int32_t pos = x * (n_bins - 1) * 256 / (W - 1); // bin position, 8 fractional bits
            int b = pos >> 8, frac = pos & 255;
            int32_t lo = smoothed_bin(b), hi = b + 1 < n_bins ? smoothed_bin(b + 1) : lo;
            v = lo + (hi - lo) * frac / 256 - floor_q4;
        }
        int32_t h = v * SPEC_ROWS / SPECTRUM_RANGE;
        column_height[x] = h < 0 ? 0 : (h >= SPEC_ROWS ? SPEC_ROWS - 1 : h);
        if (column_height[x] > tallest) tallest = column_height[x];
        int32_t c = v * WF_PALETTE / WATERFALL_RANGE;
        c = c < 0 ? 0 : (c >= WF_PALETTE ? WF_PALETTE - 1 : c);
        wf_row[3 * x] = wf_palette[3 * c];
        wf_row[3 * x + 1] = wf_palette[3 * c + 1];
        wf_row[3 * x + 2] = wf_palette[3 * c + 2];
    }
}

/*
 * Rendering cost matters (it competes with the radio DSP): instead of computing every pixel, each row starts
 * from its precomputed background row (grid, LO line, dB labels) and only columns tall enough to reach the row
 * get painted green, except over label pixels. Rows above the tallest column are a plain copy.
 */
#define LABEL_HI(v) ((((v) >> 3) & 7) == DB_LABEL)
#define LABEL_LO(v) (((v) & 7) == DB_LABEL)
// y0 counts rows of the spectrum area (0 = its top, just under the header)
static void fill_stripe(int y0) {
    uint8_t *p = stripe;
    for (int y = y0; y < y0 + STRIPE; y++, p += W / 2) {
        const uint8_t *bg = background[y];
        int threshold = SPEC_ROWS - y; // a column reaches this row if its height is at least this
        if (tallest < threshold) {
            for (int i = 0; i < W / 2; i++) p[i] = bg[i];
            continue;
        }
        for (int i = 0; i < W / 2; i++) {
            uint8_t v = bg[i];
            if (column_height[2 * i] >= threshold && !LABEL_HI(v)) v = (uint8_t)((v & 0x07) | C3_GREEN << 3);
            if (column_height[2 * i + 1] >= threshold && !LABEL_LO(v)) v = (uint8_t)((v & 0x38) | C3_GREEN);
            p[i] = v;
        }
    }
}

// Debug: spectrum_debug_pause = 1 over SWD stops new frames (the current one finishes), to tell display
// interference from other noise

void spectrum_poll(void) {
    if (ili9488_busy() || (spectrum_debug_pause && state == IDLE)) {
        return;
    }
    switch (state) {
    case IDLE:
        if (span != span_shown) {
            apply_span(); // blocking, but only ~10 KB to the panel
        } else if (header_changed()) {
            build_header();
            ili9488_set_format(ILI9488_RGB111);
            ili9488_set_window(0, 0, W - 1, HEADER - 1);
            stripe_y = 0;
            state = HEADER_DRAW;
        }
        break;
    case HEADER_DRAW:
        fill_header_stripe(stripe_y);
        ili9488_write_dma(stripe, sizeof(stripe));
        stripe_y += STRIPE;
        if (stripe_y >= HEADER) {
            state = IDLE;
        }
        break;
    case WINDOW:
        window_mid_chunk();
        if (win_k == FFT_LONG_N) {
            fft_stage = 0;
            fft_t = 0;
            state = FFT;
        }
        break;
    case FFT:
        fft_run_part(fft_stage, fft_t);
        fft_t += FFT_CHUNK;
        if (fft_t >= fft_n / 2) {
            fft_t = 0;
            if (++fft_stage == fft_log2n) {
                state = LEVELS;
            }
        }
        break;
    case LEVELS:
        compute_levels();
        ili9488_set_format(ILI9488_RGB111);
        ili9488_set_window(0, HEADER, W - 1, HEADER + SPEC_ROWS - 1);
        stripe_y = 0;
        state = SPECTRUM;
        break;
    case SPECTRUM:
        fill_stripe(stripe_y);
        ili9488_write_dma(stripe, sizeof(stripe));
        stripe_y += STRIPE;
        if (stripe_y >= SPEC_ROWS) {
            state = WATERFALL;
        }
        break;
#if ILI9488_LANDSCAPE
    case WATERFALL:
        // Landscape: the panel's scroll runs along the long side, i.e. sideways, so the waterfall rolls instead:
        // the new row overwrites the oldest one, top to bottom and round again
        ili9488_set_format(ILI9488_RGB666);
        ili9488_set_window(0, wf_line, W - 1, wf_line);
        ili9488_write_dma(wf_row, sizeof(wf_row));
        wf_line = wf_line == ILI9488_HEIGHT - 1 ? WF_TOP : wf_line + 1;
        state = SCROLL;
        break;
    case SCROLL:
        // A marker line on the next (oldest) row: where the newest row ends
        for (int i = 0; i < W / 2; i++) stripe[i] = (uint8_t)(C3_RED << 3 | C3_RED);
        ili9488_set_format(ILI9488_RGB111);
        ili9488_set_window(0, wf_line, W - 1, wf_line);
        ili9488_write_dma(stripe, W / 2);
        state = IDLE;
        break;
#else
    case WATERFALL:
        // The new row goes just above the current top of the scrolling area, then becomes the top
        wf_line = wf_line == WF_TOP ? ILI9488_HEIGHT - 1 : wf_line - 1;
        ili9488_set_format(ILI9488_RGB666);
        ili9488_set_window(0, wf_line, W - 1, wf_line);
        ili9488_write_dma(wf_row, sizeof(wf_row));
        state = SCROLL;
        break;
    case SCROLL: {
        uint8_t start[] = {wf_line >> 8, wf_line & 0xFF};
        ili9488_command(0x37, start, sizeof(start)); // VSCRSADD
        state = IDLE;
        break;
    }
#endif
    }
}
