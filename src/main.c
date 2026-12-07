#include "stm32f7xx_hal.h"
#include "board.h"
#include "utils.h"
#include "si5351.h"
#include "iq.h"

/*
 * F103 -> F722 port in progress: PORT_STAGE (CMakeLists.txt) says how far the drivers are ported;
 * the main loop only runs what already exists. Goes away once everything is ported.
 *   1: clocks + Si5351 (LO on CLK0/CLK1, MCU clock on CLK2)
 */
#ifndef PORT_STAGE
#define PORT_STAGE 1
#endif

#if PORT_STAGE >= 9
#include "i2s.h"
#include "mic.h"
#include "ssb_rx.h"
#include "ui.h"
#include "ili9488.h"
#include "spectrum.h"

// The I2S half-buffer is only 2.6 ms: refill it (and run the next RX/TX DSP chunk) between every other step
static void audio_service(void) {
    i2s_dispatch();
    ssb_rx_poll();
    iq_tx_poll();
}
#endif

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

#if PORT_STAGE >= 9
    iq_set_frequency(LO_FREQ_DEFAULT);

    ui_init(); // encoder

    ili9488_init(); // 3.5" TFT on SPI2: spectrum + waterfall; blocks ~0.5 s, before the streams start
    spectrum_init();

    iq_init();

    mic_init(); // ADC3 on PA3, paced by the 64 kHz timer started in iq_init()
    mic_start();

    i2s_init();
    i2s_start();

    while (1) {
        iq_dispatch();
        audio_service();
        mic_dispatch();
        audio_service();
        ui_poll();
        audio_service();
        si5351_poll();
        audio_service();
        spectrum_poll();
        audio_service();
    }
#else
    si5351_set_frequency_blocking(LO_FREQ_DEFAULT, SI5351_DRIVE_STRENGTH_2MA); // LO-I / LO-Q at 10 MHz

    while (1) {
        si5351_poll();
    }
#endif
}
