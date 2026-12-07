#include "ui.h"
#include "ec11.h"
#include "iq.h"
#include "utils.h"

#define RETUNE_INTERVAL_MS 20 // a retune is ~30 Si5351 register writes; don't flood I2C on a fast spin
#define DEBOUNCE_MS        20

static const uint32_t step_hz[] = {10, 100, 1000, 10000, 100000, 1000000};
static const char *const step_name[] = {"10Hz", "100Hz", "1kHz", "10kHz", "100kHz", "1MHz"};
#define N_STEPS (sizeof(step_hz) / sizeof(step_hz[0]))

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
    return step_name[step];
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
            step = (step + 1) % N_STEPS;
        }
    }
    if (button_state && !long_press_fired && now - button_pressed_ms >= UI_LONG_PRESS_MS) {
        iq_set_ptt(iq_get_ptt() == RADIO_RX ? RADIO_TX : RADIO_RX);
        long_press_fired = 1;
    }

    // Turn: tune
    int n = EC11_TakeSteps();
    if (n != 0) {
#if UI_ENCODER_REVERSE
        n = -n;
#endif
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
