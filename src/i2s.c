#include "i2s.h"
#include "board.h"
#include "stm32f7xx_hal.h"

/*
 * I2S3 master on PA15 (WS), PC10 (CK, via R51) and PB5 (SD), all AF6; NS4168 class-D amplifier.
 * I2S clock = PLLI2S R = 72 MHz (board.h), I2SDIV 11 + ODD = 23: Fs = 72e6 / (64 * 23) = 48913 Hz, as on the F103.
 * DMA1 Stream7 Ch0 (SPI3_TX) / Stream0 Ch0 (SPI3_RX) streams the circular buffer; the half / full interrupts
 * only flag which half is due, i2s_dispatch() refills it from the main loop.
 */

#define I2S_PENDING_HALF0 0x01
#define I2S_PENDING_HALF1 0x02

#define I2S_DMA_IRQ_PRIORITY 3

#if I2S_RX
#define I2S_DMA_STREAM DMA1_Stream0
#define I2S_DMA_IRQn   DMA1_Stream0_IRQn
#define I2S_DMA_FLAG_HT DMA_FLAG_HTIF0_4
#define I2S_DMA_FLAG_TC DMA_FLAG_TCIF0_4
#else
#define I2S_DMA_STREAM DMA1_Stream7
#define I2S_DMA_IRQn   DMA1_Stream7_IRQn
#define I2S_DMA_FLAG_HT DMA_FLAG_HTIF3_7
#define I2S_DMA_FLAG_TC DMA_FLAG_TCIF3_7
#endif

#define I2S_DIV 11 // 2 * 11 + 1 = 23
#define I2S_ODD 1

static uint16_t samples[I2S_N_SAMPLES];

static DMA_HandleTypeDef hdma_i2s;

static volatile uint8_t pending_mask = 0;

// Half-buffers the main loop didn't refill before the DMA came back to them (heard as clicks)
volatile uint32_t i2s_overruns = 0;

__attribute__((weak)) void on_i2s(uint16_t *buf, int n) {}

#if I2S_RX
void DMA1_Stream0_IRQHandler(void) {
#else
void DMA1_Stream7_IRQHandler(void) {
#endif
    if (__HAL_DMA_GET_FLAG(&hdma_i2s, I2S_DMA_FLAG_HT)) {
        __HAL_DMA_CLEAR_FLAG(&hdma_i2s, I2S_DMA_FLAG_HT);
        if (pending_mask & I2S_PENDING_HALF0) i2s_overruns++;
        pending_mask |= I2S_PENDING_HALF0;
    }
    if (__HAL_DMA_GET_FLAG(&hdma_i2s, I2S_DMA_FLAG_TC)) {
        __HAL_DMA_CLEAR_FLAG(&hdma_i2s, I2S_DMA_FLAG_TC);
        if (pending_mask & I2S_PENDING_HALF1) i2s_overruns++;
        pending_mask |= I2S_PENDING_HALF1;
    }
}

void i2s_init(void) {
    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_GPIOB_CLK_ENABLE();
    __HAL_RCC_GPIOC_CLK_ENABLE();
    __HAL_RCC_SPI3_CLK_ENABLE();
    __HAL_RCC_DMA1_CLK_ENABLE();

    GPIO_InitTypeDef gpio = {0};
    gpio.Mode = GPIO_MODE_AF_PP;
    gpio.Pull = GPIO_NOPULL;
    gpio.Speed = GPIO_SPEED_FREQ_LOW; // 3 MHz BCLK at most
    gpio.Alternate = GPIO_AF6_SPI3;
    gpio.Pin = GPIO_PIN_15; // WS
    HAL_GPIO_Init(GPIOA, &gpio);
    gpio.Pin = GPIO_PIN_10; // CK
    HAL_GPIO_Init(GPIOC, &gpio);
    gpio.Pin = GPIO_PIN_5;  // SD
    HAL_GPIO_Init(GPIOB, &gpio);

    // Philips, 24-bit data in 32-bit channels, clock idle low, no MCLK output
    SPI3->I2SCFGR = 0;
    SPI3->I2SPR = I2S_DIV | (I2S_ODD << SPI_I2SPR_ODD_Pos);
    SPI3->I2SCFGR = SPI_I2SCFGR_I2SMOD |
#if I2S_RX
                    (3U << SPI_I2SCFGR_I2SCFG_Pos) | // master receive
#else
                    (2U << SPI_I2SCFGR_I2SCFG_Pos) | // master transmit
#endif
                    (1U << SPI_I2SCFGR_DATLEN_Pos) | // 24 bit
                    SPI_I2SCFGR_CHLEN;               // 32-bit channel

    hdma_i2s.Instance = I2S_DMA_STREAM;
    hdma_i2s.Init.Channel = DMA_CHANNEL_0;
#if I2S_RX
    hdma_i2s.Init.Direction = DMA_PERIPH_TO_MEMORY;
#else
    hdma_i2s.Init.Direction = DMA_MEMORY_TO_PERIPH;
#endif
    hdma_i2s.Init.PeriphInc = DMA_PINC_DISABLE;
    hdma_i2s.Init.MemInc = DMA_MINC_ENABLE;
    hdma_i2s.Init.PeriphDataAlignment = DMA_PDATAALIGN_HALFWORD;
    hdma_i2s.Init.MemDataAlignment = DMA_MDATAALIGN_HALFWORD;
    hdma_i2s.Init.Mode = DMA_CIRCULAR;
    hdma_i2s.Init.Priority = DMA_PRIORITY_HIGH;
    hdma_i2s.Init.FIFOMode = DMA_FIFOMODE_DISABLE;
    HAL_DMA_Init(&hdma_i2s);
    hdma_i2s.Instance->PAR = (uint32_t)&SPI3->DR;
    hdma_i2s.Instance->M0AR = (uint32_t)samples;
    hdma_i2s.Instance->NDTR = I2S_N_SAMPLES;
    hdma_i2s.Instance->CR |= DMA_SxCR_HTIE | DMA_SxCR_TCIE;

    HAL_NVIC_SetPriority(I2S_DMA_IRQn, I2S_DMA_IRQ_PRIORITY, 0);
    HAL_NVIC_EnableIRQ(I2S_DMA_IRQn);
}

void i2s_start(void) {
#if !I2S_RX
    // TX starts from the beginning of the buffer, fill it before enabling DMA
    on_i2s(samples, I2S_N_SAMPLES);
    pending_mask = 0;
#endif
    __HAL_DMA_ENABLE(&hdma_i2s);
#if I2S_RX
    SPI3->CR2 |= SPI_CR2_RXDMAEN;
#else
    SPI3->CR2 |= SPI_CR2_TXDMAEN;
#endif
    SPI3->I2SCFGR |= SPI_I2SCFGR_I2SE;
}

void i2s_stop(void) {
    SPI3->I2SCFGR &= ~SPI_I2SCFGR_I2SE;
    SPI3->CR2 &= ~(SPI_CR2_TXDMAEN | SPI_CR2_RXDMAEN);
    __HAL_DMA_DISABLE(&hdma_i2s);
}

void i2s_dispatch(void) {
    uint8_t mask;

    __disable_irq();
    mask = pending_mask;
    pending_mask = 0;
    __enable_irq();

    // DMA position: if it is already back inside the half we are about to refill, we were too late
    uint32_t pos = I2S_N_SAMPLES - hdma_i2s.Instance->NDTR;
    if (mask & I2S_PENDING_HALF0) {
        if (pos < I2S_N_SAMPLES / 2) i2s_overruns++;
        on_i2s(&samples[0], I2S_N_SAMPLES / 2);
    }

    if (mask & I2S_PENDING_HALF1) {
        if (pos >= I2S_N_SAMPLES / 2) i2s_overruns++;
        on_i2s(&samples[I2S_N_SAMPLES / 2], I2S_N_SAMPLES / 2);
    }
}
