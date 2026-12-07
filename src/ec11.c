#include "ec11.h"
#include "stm32f7xx_hal.h"

/*
 * EC11 encoder (schematic: EC-A = PA1, EC-B = PA2, push switch EC-D = PA0; common pins to GND,
 * 100 nF on each line for debouncing). Internal pull-ups; one count per detent on the falling edge of A.
 */

#define EC11_IRQ_PRIORITY 2 // above the 64 kHz sample DMA (3) and USB (6), below the DAC DMA (0)

static volatile int steps = 0;

void EC11_Init(void) {
    __HAL_RCC_GPIOA_CLK_ENABLE();

    GPIO_InitTypeDef gpio = {0};
    gpio.Pin = GPIO_PIN_0 | GPIO_PIN_2; // switch, B
    gpio.Mode = GPIO_MODE_INPUT;
    gpio.Pull = GPIO_PULLUP;
    gpio.Speed = GPIO_SPEED_FREQ_LOW;
    HAL_GPIO_Init(GPIOA, &gpio);

    gpio.Pin = GPIO_PIN_1; // A: EXTI1 (HAL routes the line to port A in SYSCFG)
    gpio.Mode = GPIO_MODE_IT_FALLING;
    HAL_GPIO_Init(GPIOA, &gpio);

    __HAL_GPIO_EXTI_CLEAR_IT(GPIO_PIN_1);
    HAL_NVIC_SetPriority(EXTI1_IRQn, EC11_IRQ_PRIORITY, 0);
    HAL_NVIC_EnableIRQ(EXTI1_IRQn);
}

void EXTI1_IRQHandler(void) {
    if (__HAL_GPIO_EXTI_GET_IT(GPIO_PIN_1)) {
        __HAL_GPIO_EXTI_CLEAR_IT(GPIO_PIN_1);
        if (GPIOA->IDR & GPIO_PIN_2) {
            steps--;
        } else {
            steps++;
        }
    }
}

int EC11_TakeSteps(void) {
    __disable_irq();
    int s = steps;
    steps = 0;
    __enable_irq();
    return s;
}

int EC11_ButtonDown(void) {
    return (GPIOA->IDR & GPIO_PIN_0) == 0; // switch to GND, pulled up
}
