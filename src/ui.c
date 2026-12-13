#include "ui.h"
#include "ec11.h"
#include "iq.h"
#include "ssb_rx.h"
#include "utils.h"

#define RETUNE_INTERVAL_MS 20 // a retune is ~30 Si5351 register writes; don't flood I2C on a fast spin
#define DEBOUNCE_MS        20

static const uint32_t step_hz[] = {10, 100, 1000, 10000, 100000, 1000000};
static const char *const step_name[] = {"10Hz", "100Hz", "1kHz", "10kHz", "100kHz", "1MHz"};
#define N_STEPS (sizeof(step_hz) / sizeof(step_hz[0]))
#define STEP_VOLUME N_STEPS // the entry after the tuning steps: the encoder sets the volume

// Volume settings ~3 dB apart (each doubling of ssb_rx's volume is +6 dB; 16 at boot)
static const uint16_t volume_level[] = {0,   1,   2,   3,    4,    6,    8,    11,   16,   23,  32,  45,  64,
                                        90,  128, 181, 256,  362,  512,  724,  1024, 1448, 2048, 2896, 4096};
#define N_VOLUMES (int)(sizeof(volume_level) / sizeof(volume_level[0]))
static char volume_name[10];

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

const char *ui_get_step_name(void) {
    if (step != STEP_VOLUME) {
        return step_name[step];
    }
    uint16_t v = ssb_rx_get_volume(); // also follows CMD_VOLUME from the host
    char *p = volume_name;
    *p++ = 'V'; *p++ = 'o'; *p++ = 'l'; *p++ = ' ';
    if (v >= 1000) *p++ = (char)('0' + v / 1000);
    if (v >= 100) *p++ = (char)('0' + v / 100 % 10);
    if (v >= 10) *p++ = (char)('0' + v / 10 % 10);
    *p++ = (char)('0' + v % 10);
    *p = 0;
    return volume_name;
}

// Move the volume n settings along volume_level[], starting from the nearest setting to the current volume
static void change_volume(int n) {
    uint16_t v = ssb_rx_get_volume();
    int i = 0;
    while (i < N_VOLUMES - 1 && volume_level[i + 1] <= v) i++;
    if (n < 0 && volume_level[i] < v) i++; // between two settings: the first step down lands on the lower one
    i += n;
    i = i < 0 ? 0 : (i >= N_VOLUMES ? N_VOLUMES - 1 : i);
    ssb_rx_set_volume(volume_level[i]);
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
            step = (step + 1) % (N_STEPS + 1);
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
        change_volume(n);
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
