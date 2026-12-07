#include "dac.h"
#include "adc.h"
#include "stm32f7xx_hal.h"

/*
 * TX I/Q: DAC_OUT1 = PA4 = TX-I, DAC_OUT2 = PA5 = TX-Q, both triggered by TIM2 TRGO (64 kHz, see adc.c).
 * Each 32-bit word of the buffer goes to DHR12RD (I in the low half-word, Q in the high one), so both
 * channels update on the same trigger. One DMA stream feeds it, on the channel 2 request: DMA1 Stream6 Ch7.
 * The HAL has no dual-channel DMA start on the F7, so the stream and DAC_CR are driven directly.
 */

#define IQ_PENDING_HALF0 0x01
#define IQ_PENDING_HALF1 0x02

#define DAC_DMA_IRQ_PRIORITY 0 // most urgent: a late half means a gap in the transmitted signal

static uint32_t samples[DAC_N_SAMPLES];

static volatile uint8_t pending_mask = 0;

static DAC_HandleTypeDef hdac;
static DMA_HandleTypeDef hdma_dac;

__attribute__((weak)) void on_dac(uint32_t *buf, int n) {
}

void DMA1_Stream6_IRQHandler(void) {
    if (__HAL_DMA_GET_FLAG(&hdma_dac, DMA_FLAG_HTIF2_6)) {
        __HAL_DMA_CLEAR_FLAG(&hdma_dac, DMA_FLAG_HTIF2_6);
        pending_mask |= IQ_PENDING_HALF0;
    }
    if (__HAL_DMA_GET_FLAG(&hdma_dac, DMA_FLAG_TCIF2_6)) {
        __HAL_DMA_CLEAR_FLAG(&hdma_dac, DMA_FLAG_TCIF2_6);
        pending_mask |= IQ_PENDING_HALF1;
    }
}

void dac_init(void) {
    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_DAC_CLK_ENABLE();
    __HAL_RCC_DMA1_CLK_ENABLE();

    GPIO_InitTypeDef gpio = {0};
    gpio.Pin = GPIO_PIN_4 | GPIO_PIN_5;
    gpio.Mode = GPIO_MODE_ANALOG;
    gpio.Pull = GPIO_NOPULL;
    HAL_GPIO_Init(GPIOA, &gpio);

    sample_clock_init();

    hdac.Instance = DAC;
    HAL_DAC_Init(&hdac);
    DAC_ChannelConfTypeDef ch = {0};
    ch.DAC_Trigger = DAC_TRIGGER_T2_TRGO;
    ch.DAC_OutputBuffer = DAC_OUTPUTBUFFER_DISABLE; // as on the F103: the TX op-amps load the pins lightly
    HAL_DAC_ConfigChannel(&hdac, &ch, DAC_CHANNEL_1);
    HAL_DAC_ConfigChannel(&hdac, &ch, DAC_CHANNEL_2);

    hdma_dac.Instance = DMA1_Stream6;
    hdma_dac.Init.Channel = DMA_CHANNEL_7; // DAC2
    hdma_dac.Init.Direction = DMA_MEMORY_TO_PERIPH;
    hdma_dac.Init.PeriphInc = DMA_PINC_DISABLE;
    hdma_dac.Init.MemInc = DMA_MINC_ENABLE;
    hdma_dac.Init.PeriphDataAlignment = DMA_PDATAALIGN_WORD;
    hdma_dac.Init.MemDataAlignment = DMA_MDATAALIGN_WORD;
    hdma_dac.Init.Mode = DMA_CIRCULAR;
    hdma_dac.Init.Priority = DMA_PRIORITY_HIGH;
    hdma_dac.Init.FIFOMode = DMA_FIFOMODE_DISABLE;
    HAL_DMA_Init(&hdma_dac);
    hdma_dac.Instance->PAR = (uint32_t)&DAC->DHR12RD;
    hdma_dac.Instance->M0AR = (uint32_t)samples;
    hdma_dac.Instance->NDTR = DAC_N_SAMPLES;
    hdma_dac.Instance->CR |= DMA_SxCR_HTIE | DMA_SxCR_TCIE;

    HAL_NVIC_SetPriority(DMA1_Stream6_IRQn, DAC_DMA_IRQ_PRIORITY, 0);
    HAL_NVIC_EnableIRQ(DMA1_Stream6_IRQn);
}

// Runs once the sample clock runs (adc_start())
void dac_start(void) {
    __HAL_DMA_ENABLE(&hdma_dac);
    DAC->CR |= DAC_CR_EN1 | DAC_CR_EN2 | DAC_CR_DMAEN2;
}

void dac_stop(void) {
    DAC->CR &= ~(DAC_CR_DMAEN2 | DAC_CR_EN1 | DAC_CR_EN2);
    __HAL_DMA_DISABLE(&hdma_dac);
}

void dac_dispatch(void) {
    uint8_t mask;

    __disable_irq();
    mask = pending_mask;
    pending_mask = 0;
    __enable_irq();

    if (mask & IQ_PENDING_HALF0) {
        on_dac(&samples[0], DAC_N_SAMPLES / 2);
    }

    if (mask & IQ_PENDING_HALF1) {
        on_dac(&samples[DAC_N_SAMPLES / 2], DAC_N_SAMPLES / 2);
    }
}
