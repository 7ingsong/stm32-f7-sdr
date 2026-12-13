#include "ui.h"
#include "ec11.h"
#include "iq.h"
#include "ssb_rx.h"
#include "ssb_tx.h"
#include "utils.h"

#define RETUNE_INTERVAL_MS 20 // a retune is ~30 Si5351 register writes; don't flood I2C on a fast spin
#define DEBOUNCE_MS        20

static const uint32_t step_hz[] = {10, 100, 1000, 10000, 100000, 1000000};
static const char *const step_name[] = {"10Hz", "100Hz", "1kHz", "10kHz", "100kHz", "1MHz"};
#define N_STEPS (sizeof(step_hz) / sizeof(step_hz[0]))
#define STEP_VOLUME N_STEPS       // after the tuning steps: the encoder sets the receiver volume
#define STEP_MIC    (N_STEPS + 1) // then the mic gain of the on-board transmitter
#define STEP_SB     (N_STEPS + 2) // then the mode: USB/LSB of the on-board receiver and transmitter, or AM reception
#define N_ENTRIES   (N_STEPS + 3)

// Settings ~3 dB apart (each doubling of the volume or the mic gain is +6 dB; both 16 at boot). The volume goes
// up to 4096, the mic gain (one byte) up to 255
static const uint16_t level[] = {0,  1,   2,   3,   4,   6,   8,    11,   16,   23,   32,   45,  64,
                                 90, 128, 181, 255, 362, 512, 724, 1024, 1448, 2048, 2896, 4096};
#define N_LEVELS     (int)(sizeof(level) / sizeof(level[0]))
#define N_MIC_LEVELS 17 // up to 255
static char level_name[2][10]; // Vol, Mic: separate buffers, so the header sees the entry change (pointer)

static uint32_t freq;
static int step = 2; // 1 kHz
static int retune_pending;
static uint32_t last_retune_ms;

static int button_raw, button_state;
static uint32_t button_changed_ms, button_pressed_ms;
static int long_press_fired;

uint32_t ui_get_frequency(void) {
    return freq;
}

// The setting at or just below v
static int level_index(uint16_t v, int count) {
    int i = 0;
    while (i < count - 1 && level[i + 1] <= v) i++;
    return i;
}

const char *ui_get_step_name(void) {
    if (step < STEP_VOLUME) {
        return step_name[step];
    }
    if (step == STEP_SB) {
        static const char *const sb_name[] = {"Mode USB", "Mode LSB", "Mode AM"}; // the pointer changes with it
        return sb_name[iq_get_sideband()];
    }
    // In percent of the settings: 0 % = off, 100 % = the top one, each step ~3 dB. From the current value, so it
    // also follows CMD_VOLUME / CMD_MIC_GAIN from the host
    int count = step == STEP_VOLUME ? N_LEVELS : N_MIC_LEVELS;
    uint16_t v = step == STEP_VOLUME ? ssb_rx_get_volume() : ssb_tx_get_gain();
    int pct = (level_index(v, count) * 100 + (count - 1) / 2) / (count - 1);
    const char *prefix = step == STEP_VOLUME ? "Vol " : "Mic ";
    char *name = level_name[step - STEP_VOLUME], *p = name;
    while (*prefix) *p++ = *prefix++;
    if (pct >= 100) *p++ = '1';
    if (pct >= 10) *p++ = (char)('0' + pct / 10 % 10);
    *p++ = (char)('0' + pct % 10);
    *p++ = '%';
    *p = 0;
    return name;
}

// v moved n settings along level[0..count-1], starting from the setting nearest to v
static uint16_t step_level(uint16_t v, int n, int count) {
    int i = level_index(v, count);
    if (n < 0 && level[i] < v) i++; // between two settings: the first step down lands on the lower one
    i += n;
    return level[i < 0 ? 0 : (i >= count ? count - 1 : i)];
}

int ui_get_step(void) {
    return step;
}

void ui_set_step(int s) {
    if (s >= 0 && s < (int)N_ENTRIES) step = s;
}

void ui_init(void) {
    EC11_Init();
    freq = iq_get_frequency();
}

void ui_poll(void) {
    uint32_t now = get_ticks_ms();

    // Push (debounced): short = next tuning step on release, long = toggle RX/TX as soon as it's held long enough
    int down = EC11_ButtonDown();
    if (down != button_raw) {
        button_raw = down;
        button_changed_ms = now;
    } else if (button_raw != button_state && now - button_changed_ms >= DEBOUNCE_MS) {
        button_state = button_raw;
        if (button_state) {
            button_pressed_ms = now;
            long_press_fired = 0;
        } else if (!long_press_fired) {
            step = (step + 1) % N_ENTRIES;
        }
    }
    if (button_state && !long_press_fired && now - button_pressed_ms >= UI_LONG_PRESS_MS) {
        iq_set_ptt(iq_get_ptt() == RADIO_RX ? RADIO_TX : RADIO_RX);
        long_press_fired = 1;
    }

    // Turn: tune, or set the volume
    int n = EC11_TakeSteps();
#if UI_ENCODER_REVERSE
    n = -n;
#endif
    if (n != 0 && step == STEP_VOLUME) {
        ssb_rx_set_volume(step_level(ssb_rx_get_volume(), n, N_LEVELS));
    } else if (n != 0 && step == STEP_SB) {
        int sb = iq_get_sideband() + (n > 0 ? 1 : -1); // clockwise USB -> LSB -> AM
        if (sb >= SIDEBAND_USB && sb <= SIDEBAND_AM) iq_set_sideband((uint8_t)sb);
    } else if (n != 0 && step == STEP_MIC) {
        ssb_tx_set_gain((uint8_t)step_level(ssb_tx_get_gain(), n, N_MIC_LEVELS));
    } else if (n != 0) {
        int64_t f = (int64_t)freq + (int64_t)n * step_hz[step];
        if (f < LO_FREQ_MIN) f = LO_FREQ_MIN;
        if (f > LO_FREQ_MAX) f = LO_FREQ_MAX;
        freq = (uint32_t)f;
        retune_pending = 1;
    }
    if (retune_pending && now - last_retune_ms >= RETUNE_INTERVAL_MS) {
        iq_set_frequency(freq);
        last_retune_ms = now;
        retune_pending = 0;
    } else if (!retune_pending) {
        freq = iq_get_frequency(); // follow CMD_SET_FREQ from the host
    }
}
