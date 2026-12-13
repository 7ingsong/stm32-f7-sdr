#include "adc.h"
#include "board.h"
#include "stm32f7xx_hal.h"

/*
 * RX I/Q sampling: ADC1 (PA6 = RX-I, IN6) and ADC2 (PA7 = RX-Q, IN7) in dual regular simultaneous mode,
 * triggered by TIM2 TRGO at 64 kHz. DMA2 Stream0 Ch0 moves the common data register ADC->CDR (DMA mode 2:
 * ADC1 in the low half-word, ADC2 in the high one - the same I low / Q high layout as on the F103) into a
 * circular buffer; the half / full interrupts only flag which half is ready, adc_dispatch() does the work.
 *
 * TIM2 is the sample clock of the whole radio: the DAC (dac.c) and the mic ADC3 (mic.c) use its TRGO too.
 * The F7 ADCs have no TIM3 TRGO / TIM3 CC1 trigger, which the F103 version used.
 */

#define IQ_PENDING_HALF0 0x01
#define IQ_PENDING_HALF1 0x02

#define ADC_DMA_IRQ_PRIORITY 3

static volatile uint8_t pending_mask = 0;

static uint32_t samples[ADC_N_SAMPLES];

static ADC_HandleTypeDef hadc1, hadc2;
static DMA_HandleTypeDef hdma_adc;
static TIM_HandleTypeDef htim2;

/* ---- 64 kHz sample clock (TIM2 TRGO) ---- */

void sample_clock_init(void) {
    static int done;
    if (done) {
        return;
    }
    done = 1;
    __HAL_RCC_TIM2_CLK_ENABLE();
    htim2.Instance = TIM2;
    htim2.Init.Prescaler = 0;
    htim2.Init.CounterMode = TIM_COUNTERMODE_UP;
    htim2.Init.Period = TIMCLK_HZ / SAMPLE_RATE_HZ - 1; // 216 MHz / 3375
    htim2.Init.ClockDivision = TIM_CLOCKDIVISION_DIV1;
    htim2.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_DISABLE;
    HAL_TIM_Base_Init(&htim2);

    TIM_MasterConfigTypeDef master = {0};
    master.MasterOutputTrigger = TIM_TRGO_UPDATE;
    master.MasterSlaveMode = TIM_MASTERSLAVEMODE_DISABLE;
    HAL_TIMEx_MasterConfigSynchronization(&htim2, &master);
}

void sample_clock_start(void) {
    __HAL_TIM_ENABLE(&htim2);
}

void sample_clock_stop(void) {
    __HAL_TIM_DISABLE(&htim2);
}

/* ---- I/Q ADC ---- */

void DMA2_Stream0_IRQHandler(void) {
    if (__HAL_DMA_GET_FLAG(&hdma_adc, DMA_FLAG_HTIF0_4)) {
        __HAL_DMA_CLEAR_FLAG(&hdma_adc, DMA_FLAG_HTIF0_4);
        pending_mask |= IQ_PENDING_HALF0;
    }
    if (__HAL_DMA_GET_FLAG(&hdma_adc, DMA_FLAG_TCIF0_4)) {
        __HAL_DMA_CLEAR_FLAG(&hdma_adc, DMA_FLAG_TCIF0_4);
        pending_mask |= IQ_PENDING_HALF1;
    }
}

__attribute__((weak)) void on_adc(uint32_t *buf, int n) {}

void adc_dispatch(void) {
    uint8_t mask_rx;

    __disable_irq();
    mask_rx = pending_mask;
    pending_mask = 0;
    __enable_irq();

    if (mask_rx & IQ_PENDING_HALF0) {
        on_adc(&samples[0], ADC_N_SAMPLES / 2);
    }

    if (mask_rx & IQ_PENDING_HALF1) {
        on_adc(&samples[ADC_N_SAMPLES / 2], ADC_N_SAMPLES / 2);
    }
}

static void adc_config(ADC_HandleTypeDef *h, ADC_TypeDef *instance, uint32_t channel, uint32_t trigger) {
    h->Instance = instance;
    // 108 / 6 = 18 MHz (max 36). The sampling at 64 kHz = 216 MHz / 3375 folds the ADC clock's interference onto
    // lines: the ADC clock is k = 216 MHz / f_adc CPU cycles, and the sample period (3375 cycles) shifts against it
    // by 3375 mod k, so the pattern repeats every k / gcd(3375, k) samples and the lines sit at multiples of
    // 64 kHz / that. /8 (k = 16): every 4 kHz, 10-18 dB over the floor; /4 (k = 8): every 8 kHz, 10-14 dB; /6
    // (k = 12): every 16 kHz, only +-16 kHz left (~13 dB), the rest under 3 dB. Common to all ADCs: mic.c sets
    // the same.
    h->Init.ClockPrescaler = ADC_CLOCK_SYNC_PCLK_DIV6;
    h->Init.Resolution = ADC_RESOLUTION_12B;
    h->Init.ScanConvMode = DISABLE;
    h->Init.ContinuousConvMode = DISABLE;
    h->Init.DiscontinuousConvMode = DISABLE;
    h->Init.ExternalTrigConvEdge = trigger == ADC_SOFTWARE_START ? ADC_EXTERNALTRIGCONVEDGE_NONE
                                                                 : ADC_EXTERNALTRIGCONVEDGE_RISING;
    h->Init.ExternalTrigConv = trigger;
    h->Init.DataAlign = ADC_DATAALIGN_RIGHT;
    h->Init.NbrOfConversion = 1;
    h->Init.DMAContinuousRequests = DISABLE; // DMA comes from the common (multi-mode) block
    h->Init.EOCSelection = ADC_EOC_SINGLE_CONV;
    HAL_ADC_Init(h);

    ADC_ChannelConfTypeDef ch = {0};
    ch.Channel = channel;
    ch.Rank = 1;
    ch.SamplingTime = ADC_SAMPLETIME_144CYCLES; // (144 + 12) / 18 MHz = 8.7 us of the 15.6 us period
    HAL_ADC_ConfigChannel(h, &ch);
}

void adc_init(void) {
    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_ADC1_CLK_ENABLE();
    __HAL_RCC_ADC2_CLK_ENABLE();
    __HAL_RCC_DMA2_CLK_ENABLE();

    GPIO_InitTypeDef gpio = {0};
    gpio.Pin = GPIO_PIN_6 | GPIO_PIN_7;
    gpio.Mode = GPIO_MODE_ANALOG;
    gpio.Pull = GPIO_NOPULL;
    HAL_GPIO_Init(GPIOA, &gpio);

    sample_clock_init();

    adc_config(&hadc1, ADC1, ADC_CHANNEL_6, ADC_EXTERNALTRIGCONV_T2_TRGO); // master
    adc_config(&hadc2, ADC2, ADC_CHANNEL_7, ADC_SOFTWARE_START);           // slave: follows ADC1

    ADC_MultiModeTypeDef multi = {0};
    multi.Mode = ADC_DUALMODE_REGSIMULT;
    multi.DMAAccessMode = ADC_DMAACCESSMODE_2; // one 32-bit word per pair: ADC2 << 16 | ADC1
    multi.TwoSamplingDelay = ADC_TWOSAMPLINGDELAY_5CYCLES;
    HAL_ADCEx_MultiModeConfigChannel(&hadc1, &multi);

    hdma_adc.Instance = DMA2_Stream0;
    hdma_adc.Init.Channel = DMA_CHANNEL_0; // ADC1
    hdma_adc.Init.Direction = DMA_PERIPH_TO_MEMORY;
    hdma_adc.Init.PeriphInc = DMA_PINC_DISABLE;
    hdma_adc.Init.MemInc = DMA_MINC_ENABLE;
    hdma_adc.Init.PeriphDataAlignment = DMA_PDATAALIGN_WORD;
    hdma_adc.Init.MemDataAlignment = DMA_MDATAALIGN_WORD;
    hdma_adc.Init.Mode = DMA_CIRCULAR;
    hdma_adc.Init.Priority = DMA_PRIORITY_HIGH;
    hdma_adc.Init.FIFOMode = DMA_FIFOMODE_DISABLE;
    HAL_DMA_Init(&hdma_adc);
    hdma_adc.Instance->PAR = (uint32_t)&ADC->CDR;
    hdma_adc.Instance->M0AR = (uint32_t)samples;
    hdma_adc.Instance->NDTR = ADC_N_SAMPLES;
    hdma_adc.Instance->CR |= DMA_SxCR_HTIE | DMA_SxCR_TCIE;

    HAL_NVIC_SetPriority(DMA2_Stream0_IRQn, ADC_DMA_IRQ_PRIORITY, 0);
    HAL_NVIC_EnableIRQ(DMA2_Stream0_IRQn);
}

// Armed: conversions start with the first TIM2 update after sample_clock_start()
void adc_start(void) {
    __HAL_DMA_ENABLE(&hdma_adc);
    ADC->CCR |= ADC_CCR_DDS; // keep issuing DMA requests after the first buffer (circular)
    __HAL_ADC_ENABLE(&hadc2);
    __HAL_ADC_ENABLE(&hadc1);
    for (volatile int i = 0; i < 1000; i++) { // tSTAB (ADC power-up, 3 us max)
    }
}

void adc_stop(void) {
    sample_clock_stop();
    __HAL_ADC_DISABLE(&hadc1);
    __HAL_ADC_DISABLE(&hadc2);
    ADC->CCR &= ~ADC_CCR_DDS;
    __HAL_DMA_DISABLE(&hdma_adc);
}
