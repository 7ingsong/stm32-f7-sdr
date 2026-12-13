#include "ssb_rx.h"
#include "ssb_taps.h"
#include "dsp.h"
#include "i2s.h"
#include "spectrum.h"
#include <math.h>

/* ---- Demodulator: 64 kHz I/Q -> 8 kHz audio ---- */

static int16_t ai_hist[2 * A_TAPS], aq_hist[2 * A_TAPS];
static int16_t bi_hist[2 * B_TAPS], bq_hist[2 * B_TAPS];
static int16_t ci_hist[2 * C_TAPS], cq_hist[2 * C_TAPS];

static fir_hist_t ai = {ai_hist, A_TAPS, 0}, aq = {aq_hist, A_TAPS, 0};
static fir_hist_t bi = {bi_hist, B_TAPS, 0}, bq = {bq_hist, B_TAPS, 0};
static fir_hist_t ci = {ci_hist, C_TAPS, 0}, cq = {cq_hist, C_TAPS, 0};

// AM: I/Q DC removal (Q16 running means), lowpass E on I and Q, then the synchronous detector
static int16_t ei_hist[2 * E_TAPS], eq_hist[2 * E_TAPS];
static fir_hist_t ei = {ei_hist, E_TAPS, 0}, eq = {eq_hist, E_TAPS, 0};
static int32_t dc_i, dc_q;

static int a_count, b_count;

/* ---- 8 kHz audio ring, read by the I2S resampler ---- */

/*
 * The ADC and I2S both run from the 72 MHz clock: 8000 Hz = 72e6/9000, I2S = 72e6/1472.
 * Each I2S frame advances the audio by exactly 1472/9000 samples, so the buffer level never drifts.
 */
#define RATE_IN_DIV  9000 // 72e6 / 8000
#define RATE_OUT_DIV 1472 // 72e6 / 48913 (64 * 23)

#define RING_SIZE 512 // power of two
#define RING_MASK (RING_SIZE - 1)
#define PRIME     96  // 12 ms buffered before playback (the demodulator delivers 64 samples per 8 ms ADC block)

static int16_t ring[RING_SIZE];
static uint32_t ring_w;   // samples written
static uint32_t ring_r;   // samples consumed by the resampler
static uint32_t phase;    // 0..RATE_IN_DIV-1, fractional input position
static int playing;

static uint16_t volume = SSB_RX_VOLUME_DEFAULT;
static uint8_t mode = SSB_RX_LSB ? SSB_RX_MODE_LSB : SSB_RX_MODE_USB;

void ssb_rx_set_mode(uint8_t m) {
    mode = m > SSB_RX_MODE_AM ? SSB_RX_MODE_AM : m;
}

void ssb_rx_set_volume(uint16_t v) {
    volume = v > SSB_RX_VOLUME_MAX ? SSB_RX_VOLUME_MAX : v;
}

uint16_t ssb_rx_get_volume(void) {
    return volume;
}

/*
 * A whole ADC block takes ~2.5 ms to demodulate, close to the 2.6 ms I2S half-buffer: with USB streaming on top,
 * I2S refills came late and replayed stale audio (clicks). So the block is only queued here and
 * ssb_rx_poll() works through it in small chunks; the DMA leaves that half alone for the next 8 ms.
 */
#define POLL_CHUNK 64

static const uint32_t *queued_buf;
static int queued_n;
static int queued_audio; // 0: only the 8 kHz baseband for the narrow TFT spectrum, no audio

/*
 * AM, synchronous. A PLL locks onto the carrier, which stops it rotating; the signal is then detected coherently
 * along the axis of the modulation. Unlike an envelope detector this is linear (no threshold: a weak station
 * doesn't turn into noise x noise) and rides through the deep selective fades of shortwave.
 *
 * The axis is not the carrier's: C19/C20 (10 uF in the op-amp feedback, gain 1 + 56k / (82 + 1/jwC)) make the I/Q
 * amplifiers a high-pass at ~200 Hz. A carrier a few Hz off the LO comes out ~26 dB down and turned by up to ~90°,
 * while the sidebands from ~300 Hz up pass unchanged. Detected along the carrier, the two sidebands would cancel
 * instead of adding (measured on a shortwave station: sideband correlation -0.46). So after the carrier (the slow
 * mean) is taken off, the axis is the principal axis of what remains: AM sidebands lie on one line, noise doesn't.
 *
 * The mixer and ADC also leave a DC offset at 0 Hz: a slow mean (time constant 0.5 s, notch ~0.3 Hz wide) takes it
 * off I and Q first. The PLL is narrow (10 Hz), so strong low audio doesn't pull it; it locks within a fraction of a
 * second with the carrier within ~+-40 Hz of the LO, in a few seconds at ~+-100 Hz, and never past +-AM_PLL_FMAX.
 */
#define AM_PLL_BW_HZ 10.0f
#define AM_PLL_FMAX  300.0f
#define AM_AXIS_TAU  4000.0f // samples (0.5 s) of the modulation's covariance behind the axis
#define AM_AXIS_EVERY 32     // recompute the axis every 32 samples (4 ms)
#define PI_F         3.14159265f
#define BB_RATE      8000.0f

static float pll_phase, pll_freq;       // radians, radians per sample
static float carrier_i, carrier_q;      // the carrier after the PLL (slow complex mean)
static float sxx, syy, sxy;             // covariance of the modulation
static float axis_c = 1.0f, axis_s;     // cos, sin of its principal axis
static int axis_count;

static int32_t am_demodulate(int16_t bb_i, int16_t bb_q) {
    const float wn = 2 * PI_F * AM_PLL_BW_HZ / BB_RATE;
    const float k1 = 2 * 0.707f * wn, k2 = wn * wn, fmax = 2 * PI_F * AM_PLL_FMAX / BB_RATE;

    dc_i += (((int32_t)bb_i << 16) - dc_i) >> 12;
    dc_q += (((int32_t)bb_q << 16) - dc_q) >> 12;
    const int16_t *xei = fir_push(&ei, sat16(bb_i - (dc_i >> 16)));
    const int16_t *xeq = fir_push(&eq, sat16(bb_q - (dc_q >> 16)));
    float i = (float)(fir_dot(taps_e, xei, E_TAPS) >> 14);
    float q = (float)(fir_dot(taps_e, xeq, E_TAPS) >> 14);

    // PLL: rotate back by the carrier phase, so the carrier stands still
    float c = cosf(pll_phase), s = sinf(pll_phase);
    float re = i * c + q * s;
    float im = q * c - i * s;
    float err = atan2f(im, re);
    pll_freq += k2 * err;
    if (pll_freq > fmax) pll_freq = fmax;
    if (pll_freq < -fmax) pll_freq = -fmax;
    pll_phase += pll_freq + k1 * err;
    if (pll_phase > PI_F) pll_phase -= 2 * PI_F;
    if (pll_phase < -PI_F) pll_phase += 2 * PI_F;

    // Take the carrier off (~0.25 s mean, well below the lowest audio): the modulation is left
    carrier_i += (re - carrier_i) * (1.0f / 2048);
    carrier_q += (im - carrier_q) * (1.0f / 2048);
    float a = re - carrier_i, b = im - carrier_q;

    // Its principal axis, from the slow covariance
    sxx += (a * a - sxx) * (1.0f / AM_AXIS_TAU);
    syy += (b * b - syy) * (1.0f / AM_AXIS_TAU);
    sxy += (a * b - sxy) * (1.0f / AM_AXIS_TAU);
    if (++axis_count >= AM_AXIS_EVERY) {
        axis_count = 0;
        float ang = 0.5f * atan2f(2 * sxy, sxx - syy);
        axis_c = cosf(ang);
        axis_s = sinf(ang);
    }
    return (int32_t)(a * axis_c + b * axis_s); // carrier amplitude A at depth m -> audio ~A*m
}

static void demodulate(const uint32_t *buf, int n) {
    for (int i = 0; i < n; i++) {
        const int16_t *xai = fir_push(&ai, (int16_t)(((int32_t)(buf[i] & 0xFFFF) - 2048) << 4));
        const int16_t *xaq = fir_push(&aq, (int16_t)(((int32_t)(buf[i] >> 16) - 2048) << 4));
        if (++a_count < 4) continue;
        a_count = 0;

        const int16_t *xbi = fir_push(&bi, sat16(fir_dot(taps_a, xai, A_TAPS) >> 15)); // 16 kHz
        const int16_t *xbq = fir_push(&bq, sat16(fir_dot(taps_a, xaq, A_TAPS) >> 15));
        if (++b_count < 2) continue;
        b_count = 0;

        int16_t bb_i = sat16(fir_dot(taps_b, xbi, B_TAPS) >> 15); // 8 kHz complex baseband
        int16_t bb_q = sat16(fir_dot(taps_b, xbq, B_TAPS) >> 15);
        spectrum_baseband(bb_i, bb_q); // the narrow TFT spectrum
        if (!queued_audio) continue;
        if (mode == SSB_RX_MODE_AM) {
            ring[ring_w++ & RING_MASK] = sat16(am_demodulate(bb_i, bb_q));
            continue;
        }
        const int16_t *xci = fir_push(&ci, bb_i);
        const int16_t *xcq = fir_push(&cq, bb_q);

        // Real part of the complex band-pass: Re{(hr + j*hi)(I + j*Q)} = hr*I - hi*Q; LSB uses conjugate taps
        int32_t re = fir_dot(taps_c_re, xci, C_TAPS);
        int32_t im = fir_dot(taps_c_im, xcq, C_TAPS);
        int32_t audio = (mode == SSB_RX_MODE_LSB ? re + im : re - im) >> 14;
        ring[ring_w++ & RING_MASK] = sat16(audio);
    }
}

// Called from the main loop with each ADC DMA half-buffer: low half-word = ADC1 (I), high = ADC2 (Q)
void ssb_rx_process_adc(const uint32_t *buf, int n, int audio) {
    if (queued_n > 0) {
        demodulate(queued_buf, queued_n); // previous block not finished (shouldn't happen): finish it now
    }
    queued_buf = buf;
    queued_n = n;
    queued_audio = audio;
}

void ssb_rx_poll(void) {
    if (queued_n == 0) {
        return;
    }
    int n = queued_n < POLL_CHUNK ? queued_n : POLL_CHUNK;
    demodulate(queued_buf, n);
    queued_buf += n;
    queued_n -= n;
}

static int32_t resample_next(void) {
    phase += RATE_OUT_DIV;
    while (phase >= RATE_IN_DIV) {
        phase -= RATE_IN_DIV;
        ring_r++;
    }

    int32_t fill = (int32_t)(ring_w - ring_r);
    if (fill < 0 || fill > RING_SIZE - R_TAPS) {
        playing = 0; // underrun or overrun: re-prime
        return 0;
    }

    const int16_t *h = &taps_r[(phase * R_PHASES / RATE_IN_DIV) * R_TAPS];
    uint32_t newest = (ring_r - 1) & RING_MASK;
    int32_t acc = 0;
    if (newest >= R_TAPS - 1) {
        // Window doesn't wrap (almost always): walk the ring directly, no masking per tap
        const int16_t *x = &ring[newest];
        for (int k = 0; k < R_TAPS; k += 4) {
            acc += h[k] * x[-k] + h[k + 1] * x[-k - 1] + h[k + 2] * x[-k - 2] + h[k + 3] * x[-k - 3];
        }
    } else {
        for (int k = 0; k < R_TAPS; k++) {
            acc += h[k] * ring[(newest - k) & RING_MASK];
        }
    }
    return acc >> 15;
}

// I2S DMA half-buffer: n half-words, 4 per stereo frame (L_hi, L_lo, R_hi, R_lo)
void on_i2s(uint16_t *buf, int n) {
    for (int i = 0; i < n; i += 4) {
        int32_t s = 0;

        if (!playing && (int32_t)(ring_w - ring_r) >= PRIME) {
            ring_r = ring_w - PRIME;
            phase = 0;
            playing = 1;
        }
        if (playing) {
            s = resample_next() * volume; // 16-bit x up to 2^12: fits int32, clipped to 24 bits below
            if (s > 0x7FFFFF) s = 0x7FFFFF;
            if (s < -0x800000) s = -0x800000;
        }

        i2s_put24(&buf[i], s);     // L
        i2s_put24(&buf[i + 2], s); // R
    }
}
