#include "stm32f7xx_hal.h"
#include "board.h"
#include "utils.h"
#include "si5351.h"
#include "iq.h"
#include "ssb_rx.h"
#include "ui.h"
#include "ili9488.h"
#include "spectrum.h"
#include "mic.h"
#include "i2s.h"
#include "settings.h"

// The I2S half-buffer is only 2.6 ms: refill it (and run the next RX/TX DSP chunk) between every other step
static void audio_service(void) {
    i2s_dispatch();
    ssb_rx_poll();
    iq_tx_poll();
}

int main(void) {
    HAL_Init(); // SysTick 1 ms on the HSI 16 MHz boot clock, NVIC priority grouping 4 (no sub-priorities)
    SCB_EnableICache();

#if BOARD_HSE_SI5351
    si5351_init();      // I2C1 on HSI; all outputs off
    si5351_clk2_mcu();  // HSE for the MCU (BOARD_HSE_HZ)
    clock_init();       // -> 216 MHz
#else
    clock_init();       // -> 216 MHz from the 8 MHz crystal
    si5351_init();      // I2C1 on HSI; all outputs off
#endif
    iq_set_frequency(LO_FREQ_DEFAULT);
    settings_load(); // the saved frequency, volume, mode... (may erase the settings sector: before the audio starts)

    ui_init(); // encoder

    ili9488_init(); // 3.5" TFT on SPI2: spectrum + waterfall; blocks ~0.5 s, before the streams start
    spectrum_init();

    iq_init(); // USB, DAC, I/Q ADC, 64 kHz sample clock

    mic_init(); // ADC3 on PA3, paced by the same 64 kHz sample clock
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
        settings_poll();
    }
}
