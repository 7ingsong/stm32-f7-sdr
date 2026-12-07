#include "stm32f7xx_hal.h"
#include "board.h"
#include "utils.h"
#include "si5351.h"
#include "iq.h"
#include "ssb_rx.h"
#include "ui.h"
#include "ili9488.h"
#include "spectrum.h"

/*
 * F103 -> F722 port in progress: PORT_STAGE (CMakeLists.txt) says how far the drivers are ported;
 * the main loop only runs what already exists. Goes away once everything is ported.
 *   4: I/Q ADC + DAC + USB protocol + encoder + TFT (no mic, no I2S audio yet)
 *   6: + mic ADC3
 *   7: + I2S audio
 */
#ifndef PORT_STAGE
#define PORT_STAGE 7
#endif

#if PORT_STAGE >= 6
#include "mic.h"
#endif
#if PORT_STAGE >= 7
#include "i2s.h"
#endif

// The I2S half-buffer is only 2.6 ms: refill it (and run the next RX/TX DSP chunk) between every other step
static void audio_service(void) {
#if PORT_STAGE >= 7
    i2s_dispatch();
#endif
    ssb_rx_poll();
    iq_tx_poll();
}

int main(void) {
    HAL_Init(); // SysTick 1 ms on the HSI 16 MHz boot clock, NVIC priority grouping 4 (no sub-priorities)
    SCB_EnableICache();

#if BOARD_HSE_SI5351
    si5351_init();      // I2C1 on HSI; all outputs off
    si5351_clk2_8mhz(); // HSE for the MCU
    clock_init();       // -> 216 MHz
#else
    clock_init();       // -> 216 MHz from the 8 MHz crystal
    si5351_init();      // I2C1 on HSI; all outputs off
#endif
    iq_set_frequency(LO_FREQ_DEFAULT);

    ui_init(); // encoder

    ili9488_init(); // 3.5" TFT on SPI2: spectrum + waterfall; blocks ~0.5 s, before the streams start
    spectrum_init();

    iq_init(); // USB, DAC, I/Q ADC, 64 kHz sample clock

#if PORT_STAGE >= 6
    mic_init(); // ADC3 on PA3, paced by the same 64 kHz sample clock
    mic_start();
#endif

#if PORT_STAGE >= 7
    i2s_init();
    i2s_start();
#endif

    while (1) {
        iq_dispatch();
        audio_service();
#if PORT_STAGE >= 6
        mic_dispatch();
        audio_service();
#endif
        ui_poll();
        audio_service();
        si5351_poll();
        audio_service();
        spectrum_poll();
        audio_service();
    }
}
