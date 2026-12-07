#include "stm32f7xx_hal.h"
#include "board.h"
#include "utils.h"
#include "si5351.h"
#include "iq.h"

/*
 * F103 -> F722 port in progress: PORT_STAGE (CMakeLists.txt) says how far the drivers are ported;
 * the main loop only runs what already exists. Goes away once everything is ported.
 *   1: clocks + Si5351 (LO-I / LO-Q)
 *   2: + USB CDC transport and the frame protocol (PING, SET_FREQ only: the full handler is in iq.c)
 *   3: + encoder and TFT (header with frequency / mode / step; no spectrum data yet)
 */
#ifndef PORT_STAGE
#define PORT_STAGE 1
#endif

#if PORT_STAGE >= 3 && PORT_STAGE < 9
#include "ui.h"
#include "ili9488.h"
#include "spectrum.h"
#endif

#if PORT_STAGE >= 2 && PORT_STAGE < 9
#include "command.h"
#include "transport.h"

// Bring-up stand-ins for iq.c: LO and radio mode only
static uint32_t lo = LO_FREQ_DEFAULT;
static uint8_t ptt = RADIO_RX;

void iq_set_frequency(uint32_t frequency) {
    lo = frequency;
    si5351_set_frequency((int32_t)frequency, SI5351_DRIVE_STRENGTH_2MA);
}
uint32_t iq_get_frequency(void) { return lo; }
uint8_t iq_get_ptt(void) { return ptt; }
void iq_set_ptt(uint8_t mode) { ptt = mode > RADIO_DUPLEX ? RADIO_DUPLEX : mode; }

// Bring-up subset of iq.c's command_handler()
static void bringup_command_handler(const frame_t *frame) {
    switch (frame->command.cmd) {
        case CMD_PING: {
            static const uint8_t pong[] = {'P', 'O', 'N', 'G'};
            command_send(RESP_ACK, frame->command.seq, pong, sizeof(pong));
            break;
        }
        case CMD_SET_FREQ:
            if (frame->command.len == 4) {
                uint32_t f = (uint32_t)frame->payload[0] | ((uint32_t)frame->payload[1] << 8) |
                             ((uint32_t)frame->payload[2] << 16) | ((uint32_t)frame->payload[3] << 24);
                if (f < LO_FREQ_MIN || f > LO_FREQ_MAX) {
                    command_send_error(frame->command.seq, ERR_BAD_PAYLOAD, CMD_SET_FREQ);
                    break;
                }
                iq_set_frequency(f);
            }
            command_send(RESP_ACK, frame->command.seq, (const uint8_t *)&lo, sizeof(lo));
            break;
        default:
            command_send_error(frame->command.seq, ERR_BAD_COMMAND, frame->command.cmd);
            break;
    }
}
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

#if PORT_STAGE >= 3
    ui_init();
    ili9488_init();
    spectrum_init();
#endif
#if PORT_STAGE >= 2
    transport_init();
#endif

    while (1) {
        si5351_poll();
#if PORT_STAGE >= 2
        command_dispatch(bringup_command_handler);
#endif
#if PORT_STAGE >= 3
        ui_poll();
        spectrum_poll();
#endif
    }
#endif
}
