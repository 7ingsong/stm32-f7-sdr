#ifndef _BOARD
#define _BOARD

/*
 * STM32F722RET6 SDR board (schematic "STM32F722-SDR" V1.0, 2026-10-22): pins and clocks in one place.
 *
 * Clock tree
 *   HSE = BOARD_HSE_HZ (8 MHz by default, set in CMake: -DBOARD_HSE_HZ=...), from one of two sources (BOARD_HSE_SI5351):
 *     1: Si5351 CLK2 -> R54 -> PH0, HSE bypass (X2 removed, R54 fitted), the default. The MCU boots on HSI
 *        16 MHz and programs the Si5351 over I2C1 (clocked from HSI, so independent of SYSCLK) before switching
 *        to the PLL. MCU, sample clock, I2S and USB then all run from the 0.5 ppm TCXO, in step with the LO.
 *     0: crystal X2 on PH0/PH1 (schematic: DNP), HSE oscillator on; CLK2 stays off.
 *   The Si5351 itself (LO-I / LO-Q) always runs from its own 26 MHz TCXO X3.
 *     PLL:    HSE / M (HSE / 2 MHz, 4 at 8 MHz) = 2 MHz -> x N 216 = 432 MHz -> / P 2 = 216 MHz SYSCLK, / Q 9 = 48 MHz USB
 *     PLLI2S: 2 MHz x 216 = 432 MHz -> / R 6 = 72 MHz I2S clock (same as the F103's SYSCLK: 48913 Hz frames)
 *     HCLK 216 MHz, APB1 54 MHz, APB2 108 MHz; TIMPRE set: every timer runs at 216 MHz
 *
 * Pins
 *   PA0  EC-D   encoder push switch (to GND)          PA13 SWDIO       PA14 SWCLK
 *   PA1  EC-A   encoder A (EXTI1)                     PA11 USB D-      PA12 USB D+  (OTG_FS)
 *   PA2  EC-B   encoder B                             PB6  I2C1 SCL    PB7  I2C1 SDA  (AF4, Si5351)
 *   PA3  MIC-ADC  ADC3_IN3                            PA15 I2S3 WS     PC10 I2S3 CK   PB5 I2S3 SD (AF6, NS4168)
 *   PA4  TX-I   DAC_OUT1                              PB12 LCD CS      PB13 LCD SCK (SPI2 AF5)
 *   PA5  TX-Q   DAC_OUT2                              PB14 LCD DC      PB15 LCD MOSI (SPI2 AF5)
 *   PA6  RX-I   ADC12_IN6                             GPIO-H2 header: PA10, PA9, PA8 (MCO1), PC9 (MCO2)
 *   PA7  RX-Q   ADC12_IN7
 *   PB3 can carry I2S3 CK instead of PC10 (R26, not fitted): leave it alone.
 */

// HSE source, see above. Must match the board: crystal and Si5351 must not both drive OSC_IN.
#ifndef BOARD_HSE_SI5351
#define BOARD_HSE_SI5351 1
#endif

#ifndef BOARD_HSE_HZ
#define BOARD_HSE_HZ 8000000U
#endif
// The PLL input stays at 2 MHz, so HSE must be a whole number of 2 MHz (6..26 MHz keeps the Si5351 PLL >= 600 MHz)
#if (BOARD_HSE_HZ % 2000000U) || BOARD_HSE_HZ < 6000000U || BOARD_HSE_HZ > 26000000U
#error "BOARD_HSE_HZ must be a multiple of 2 MHz in 6..26 MHz"
#endif
#if !BOARD_HSE_SI5351 && BOARD_HSE_HZ != 8000000U
#error "crystal X2 is 8 MHz: other HSE frequencies need BOARD_HSE_SI5351"
#endif

#define SYSCLK_HZ    216000000U
#define TIMCLK_HZ    216000000U // all timers (TIMPRE)
#define I2SCLK_HZ    72000000U  // PLLI2S R output

// 1 = clock check outputs on the GPIO-H2 header: PA8 = MCO1 = HSE (8 MHz),
// PC9 = MCO2 = SYSCLK / 5 (43.2 MHz). Bring-up only: fast edges next to the radio.
#ifndef BOARD_MCO_DEBUG
#define BOARD_MCO_DEBUG 0
#endif

#endif
