#include "mic.h"
#include "adc.h"
#include "stm32f7xx_hal.h"

/*
 * Microphone preamp on PA3 = ADC3_IN3, converted on every TIM2 TRGO (the 64 kHz sample clock, adc.c) together
 * with the I/Q pair. DMA2 Stream1 Ch2 fills a circular buffer; no interrupt: mic_dispatch() polls the half /
 * full flags (the F103 version did the same, its IRQ being shared with the DAC).
 */

static uint16_t samples[MIC_N_SAMPLES];

static ADC_HandleTypeDef hadc3;
static DMA_HandleTypeDef hdma_mic;

__attribute__((weak)) void on_mic(uint16_t *buf, int n) {}

void mic_init(void) {
    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_ADC3_CLK_ENABLE();
    __HAL_RCC_DMA2_CLK_ENABLE();

    GPIO_InitTypeDef gpio = {0};
    gpio.Pin = GPIO_PIN_3;
    gpio.Mode = GPIO_MODE_ANALOG;
    gpio.Pull = GPIO_NOPULL;
    HAL_GPIO_Init(GPIOA, &gpio);

    sample_clock_init();

    hadc3.Instance = ADC3;
    hadc3.Init.ClockPrescaler = ADC_CLOCK_SYNC_PCLK_DIV8; // common to all ADCs: same as adc.c
    hadc3.Init.Resolution = ADC_RESOLUTION_12B;
    hadc3.Init.ScanConvMode = DISABLE;
    hadc3.Init.ContinuousConvMode = DISABLE;
    hadc3.Init.DiscontinuousConvMode = DISABLE;
    hadc3.Init.ExternalTrigConvEdge = ADC_EXTERNALTRIGCONVEDGE_RISING;
    hadc3.Init.ExternalTrigConv = ADC_EXTERNALTRIGCONV_T2_TRGO;
    hadc3.Init.DataAlign = ADC_DATAALIGN_RIGHT;
    hadc3.Init.NbrOfConversion = 1;
    hadc3.Init.DMAContinuousRequests = ENABLE; // DDS: keep requesting DMA in circular mode
    hadc3.Init.EOCSelection = ADC_EOC_SINGLE_CONV;
    HAL_ADC_Init(&hadc3);

    ADC_ChannelConfTypeDef ch = {0};
    ch.Channel = ADC_CHANNEL_3;
    ch.Rank = 1;
    ch.SamplingTime = ADC_SAMPLETIME_144CYCLES; // 11.6 us of the 15.6 us period
    HAL_ADC_ConfigChannel(&hadc3, &ch);

    hdma_mic.Instance = DMA2_Stream1;
    hdma_mic.Init.Channel = DMA_CHANNEL_2; // ADC3
    hdma_mic.Init.Direction = DMA_PERIPH_TO_MEMORY;
    hdma_mic.Init.PeriphInc = DMA_PINC_DISABLE;
    hdma_mic.Init.MemInc = DMA_MINC_ENABLE;
    hdma_mic.Init.PeriphDataAlignment = DMA_PDATAALIGN_HALFWORD;
    hdma_mic.Init.MemDataAlignment = DMA_MDATAALIGN_HALFWORD;
    hdma_mic.Init.Mode = DMA_CIRCULAR;
    hdma_mic.Init.Priority = DMA_PRIORITY_MEDIUM;
    hdma_mic.Init.FIFOMode = DMA_FIFOMODE_DISABLE;
    HAL_DMA_Init(&hdma_mic);
    hdma_mic.Instance->PAR = (uint32_t)&ADC3->DR;
    hdma_mic.Instance->M0AR = (uint32_t)samples;
    hdma_mic.Instance->NDTR = MIC_N_SAMPLES;
}

// Joins the running sample clock: the first conversion comes with the next TIM2 update
void mic_start(void) {
    __HAL_DMA_CLEAR_FLAG(&hdma_mic, DMA_FLAG_HTIF1_5 | DMA_FLAG_TCIF1_5);
    __HAL_DMA_ENABLE(&hdma_mic);
    ADC3->CR2 |= ADC_CR2_DMA;
    __HAL_ADC_ENABLE(&hadc3);
}

void mic_stop(void) {
    __HAL_ADC_DISABLE(&hadc3);
    ADC3->CR2 &= ~ADC_CR2_DMA;
    __HAL_DMA_DISABLE(&hdma_mic);
}

void mic_dispatch(void) {
    if (__HAL_DMA_GET_FLAG(&hdma_mic, DMA_FLAG_HTIF1_5)) {
        __HAL_DMA_CLEAR_FLAG(&hdma_mic, DMA_FLAG_HTIF1_5);
        on_mic(&samples[0], MIC_N_SAMPLES / 2);
    }
    if (__HAL_DMA_GET_FLAG(&hdma_mic, DMA_FLAG_TCIF1_5)) {
        __HAL_DMA_CLEAR_FLAG(&hdma_mic, DMA_FLAG_TCIF1_5);
        on_mic(&samples[MIC_N_SAMPLES / 2], MIC_N_SAMPLES / 2);
    }
}
