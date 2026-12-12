#include "utils.h"
#include "board.h"
#include "stm32f7xx_hal.h"

// Clock setup failed (HSE never came up: crystal X2 not oscillating / no 8 MHz from the Si5351 CLK2?). Stop here, visible to a debugger.
static void clock_fail(void) {
    __disable_irq();
    while (1) {
    }
}

/*
 * HSI 16 MHz -> 216 MHz PLL from the HSE (BOARD_HSE_HZ: crystal X2, or the Si5351 CLK2: BOARD_HSE_SI5351 in board.h;
 * in that case call it after si5351_clk2_mcu()).
 * The HAL tick keeps counting milliseconds across the switch (HAL_RCC_ClockConfig() re-arms SysTick).
 */
void clock_init(void) {
    RCC_OscInitTypeDef osc = {0};
    RCC_ClkInitTypeDef clk = {0};
    RCC_PeriphCLKInitTypeDef periph = {0};

    __HAL_RCC_PWR_CLK_ENABLE();
    __HAL_PWR_VOLTAGESCALING_CONFIG(PWR_REGULATOR_VOLTAGE_SCALE1);

    // Start from HSE off with HSEBYP clear: a reset from the debugger can leave HSEBYP set by a previous
    // (bypass) firmware, and HAL's RCC_HSE_ON only sets HSEON, so the crystal oscillator would stay disabled.
    // HSEBYP can only change while HSE is off; we still run on HSI here.
    CLEAR_BIT(RCC->CR, RCC_CR_HSEON);
    while (RCC->CR & RCC_CR_HSERDY) {
    }
    CLEAR_BIT(RCC->CR, RCC_CR_HSEBYP);

    osc.OscillatorType = RCC_OSCILLATORTYPE_HSE;
#if BOARD_HSE_SI5351
    osc.HSEState = RCC_HSE_BYPASS; // square wave from the Si5351 on OSC_IN
#else
    osc.HSEState = RCC_HSE_ON;     // 8 MHz crystal X2
#endif
    osc.PLL.PLLState = RCC_PLL_ON;
    osc.PLL.PLLSource = RCC_PLLSOURCE_HSE;
    osc.PLL.PLLM = BOARD_HSE_HZ / 2000000U; // 2 MHz VCO input (shared with PLLI2S)
    osc.PLL.PLLN = 216;            // 432 MHz VCO
    osc.PLL.PLLP = RCC_PLLP_DIV2;  // 216 MHz
    osc.PLL.PLLQ = 9;              // 48 MHz for USB
    if (HAL_RCC_OscConfig(&osc) != HAL_OK) {
        clock_fail();
    }

    // Above 180 MHz the regulator needs over-drive (RM0431 "Voltage regulator", DS11853 operating conditions)
    if (HAL_PWREx_EnableOverDrive() != HAL_OK) {
        clock_fail();
    }

    clk.ClockType = RCC_CLOCKTYPE_HCLK | RCC_CLOCKTYPE_SYSCLK | RCC_CLOCKTYPE_PCLK1 | RCC_CLOCKTYPE_PCLK2;
    clk.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
    clk.AHBCLKDivider = RCC_SYSCLK_DIV1;  // 216 MHz
    clk.APB1CLKDivider = RCC_HCLK_DIV4;   // 54 MHz
    clk.APB2CLKDivider = RCC_HCLK_DIV2;   // 108 MHz
    if (HAL_RCC_ClockConfig(&clk, FLASH_LATENCY_7) != HAL_OK) {
        clock_fail();
    }

    // Timers at HCLK: 216 MHz / 3375 = exactly 64 kHz for the ADC / DAC sample clock
    __HAL_RCC_TIMCLKPRESCALER(RCC_TIMPRES_ACTIVATED);

    // I2S from PLLI2S (72 MHz, see board.h), USB 48 MHz from the main PLL Q output
    periph.PeriphClockSelection = RCC_PERIPHCLK_I2S | RCC_PERIPHCLK_CLK48;
    periph.I2sClockSelection = RCC_I2SCLKSOURCE_PLLI2S;
    periph.PLLI2S.PLLI2SN = 216;
    periph.PLLI2S.PLLI2SR = 6;
    periph.PLLI2S.PLLI2SQ = 2; // unused (SAI), must be a valid value
    periph.Clk48ClockSelection = RCC_CLK48SOURCE_PLL;
    if (HAL_RCCEx_PeriphCLKConfig(&periph) != HAL_OK) {
        clock_fail();
    }

#if BOARD_MCO_DEBUG
    HAL_RCC_MCOConfig(RCC_MCO1, RCC_MCO1SOURCE_HSE, RCC_MCODIV_1);     // PA8: 8.000 MHz
    HAL_RCC_MCOConfig(RCC_MCO2, RCC_MCO2SOURCE_SYSCLK, RCC_MCODIV_5);  // PC9: 43.2 MHz
#endif
}

void delay_ms(uint32_t ms) {
    HAL_Delay(ms);
}

uint32_t get_ticks_ms(void) {
    return HAL_GetTick();
}
