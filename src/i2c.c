#include "i2c.h"
#include "stm32f7xx_hal.h"

/*
 * I2C1 on PB6 (SCL) / PB7 (SDA), AF4, 4.7k pull-ups on the board; Si5351 only.
 * The kernel clock is HSI (16 MHz), not PCLK1: the bus is first used on the boot clock to start the Si5351
 * (which then clocks the MCU), and the timing must not change when SYSCLK switches to the PLL.
 */

// RM0431 "Examples of timing settings for fI2CCLK = 16 MHz", Fast-mode 400 kHz:
// PRESC 1, SCLDEL 3, SDADEL 2, SCLH 3, SCLL 9
#define I2C_TIMING_400K_HSI16 0x10320309U

// Per transfer: 9 bytes at 400 kHz take ~0.25 ms; this only trips on a missing or stuck device
#define I2C_TIMEOUT_MS 2

static I2C_HandleTypeDef hi2c1;

void I2C1_Init(void) {
    RCC_PeriphCLKInitTypeDef periph = {0};
    periph.PeriphClockSelection = RCC_PERIPHCLK_I2C1;
    periph.I2c1ClockSelection = RCC_I2C1CLKSOURCE_HSI;
    HAL_RCCEx_PeriphCLKConfig(&periph);

    __HAL_RCC_GPIOB_CLK_ENABLE();
    __HAL_RCC_I2C1_CLK_ENABLE();

    GPIO_InitTypeDef gpio = {0};
    gpio.Pin = GPIO_PIN_6 | GPIO_PIN_7;
    gpio.Mode = GPIO_MODE_AF_OD;
    gpio.Pull = GPIO_NOPULL;
    gpio.Speed = GPIO_SPEED_FREQ_LOW;
    gpio.Alternate = GPIO_AF4_I2C1;
    HAL_GPIO_Init(GPIOB, &gpio);

    hi2c1.Instance = I2C1;
    hi2c1.Init.Timing = I2C_TIMING_400K_HSI16;
    hi2c1.Init.OwnAddress1 = 0;
    hi2c1.Init.AddressingMode = I2C_ADDRESSINGMODE_7BIT;
    hi2c1.Init.DualAddressMode = I2C_DUALADDRESS_DISABLE;
    hi2c1.Init.OwnAddress2 = 0;
    hi2c1.Init.OwnAddress2Masks = I2C_OA2_NOMASK;
    hi2c1.Init.GeneralCallMode = I2C_GENERALCALL_DISABLE;
    hi2c1.Init.NoStretchMode = I2C_NOSTRETCH_DISABLE;
    HAL_I2C_Init(&hi2c1);
    HAL_I2CEx_ConfigAnalogFilter(&hi2c1, I2C_ANALOGFILTER_ENABLE);
}

// Returns 0 on success, 1 if the device didn't answer (NACK, bus stuck, timeout) instead of hanging
int I2C_Write(uint8_t address, const uint8_t *data, uint16_t size) {
    return HAL_I2C_Master_Transmit(&hi2c1, (uint16_t)(address << 1), (uint8_t *)data, size, I2C_TIMEOUT_MS) != HAL_OK;
}

int I2C_WriteByte(uint8_t address, uint8_t reg, uint8_t value) {
    uint8_t buf[2] = {reg, value};
    return I2C_Write(address, buf, sizeof(buf));
}
