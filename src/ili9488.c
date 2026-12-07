#include "ili9488.h"
#include "stm32f7xx_hal.h"
#include "utils.h"

/*
 * SPI2 TX only (one-line bidirectional mode, output enabled), 8-bit frames, mode 0, software CS.
 * Pixel data by DMA1 Stream4 Channel0 (SPI2_TX), polled from the main loop: no interrupt.
 */

#define CS_PIN GPIO_PIN_12
#define DC_PIN GPIO_PIN_14

// The F7 GPIO has no BRR: the upper half of BSRR resets
#define CS_LOW()   (GPIOB->BSRR = (uint32_t)CS_PIN << 16)
#define CS_HIGH()  (GPIOB->BSRR = CS_PIN)
#define DC_CMD()   (GPIOB->BSRR = (uint32_t)DC_PIN << 16)
#define DC_DATA()  (GPIOB->BSRR = DC_PIN)

// SPI2 runs from APB1 = 54 MHz. /8 = 6.75 MHz with the slowest GPIO edges (on the F103, 50 MHz edges put
// ticks into the RX-Q amplifier). /4 = 13.5 MHz may need GPIO_SPEED_FREQ_MEDIUM: check the RX noise.
#ifndef ILI9488_SPI_PRESCALER
#define ILI9488_SPI_PRESCALER SPI_BAUDRATEPRESCALER_8
#endif

static SPI_HandleTypeDef hspi2;
static DMA_HandleTypeDef hdma_tx;

static ili9488_format_t format = ILI9488_RGB666;
static int dma_active;

// The SPI data register takes 8 bits per access only when written as a byte: a 32-bit write would put
// two frames into the TX FIFO (data packing)
#define SPI2_DR8 (*(volatile uint8_t *)&SPI2->DR)

// Wait until the last byte has really left the shift register: TX FIFO empty, then not busy
static void spi_drain(void) {
    while (SPI2->SR & SPI_SR_FTLVL) {
    }
    while (SPI2->SR & SPI_SR_BSY) {
    }
}

int ili9488_busy(void) {
    if (!dma_active) {
        return 0;
    }
    if (!__HAL_DMA_GET_FLAG(&hdma_tx, __HAL_DMA_GET_TC_FLAG_INDEX(&hdma_tx))) {
        return 1;
    }
    spi_drain();
    __HAL_DMA_DISABLE(&hdma_tx);
    __HAL_DMA_CLEAR_FLAG(&hdma_tx, __HAL_DMA_GET_TC_FLAG_INDEX(&hdma_tx) | __HAL_DMA_GET_HT_FLAG_INDEX(&hdma_tx) |
                                       __HAL_DMA_GET_TE_FLAG_INDEX(&hdma_tx) | __HAL_DMA_GET_FE_FLAG_INDEX(&hdma_tx) |
                                       __HAL_DMA_GET_DME_FLAG_INDEX(&hdma_tx));
    CS_HIGH();
    dma_active = 0;
    return 0;
}

static void wait_idle(void) {
    while (ili9488_busy());
}

static void spi_send(const uint8_t *data, uint16_t len) {
    for (uint16_t i = 0; i < len; i++) {
        while (!(SPI2->SR & SPI_SR_TXE)) {
        }
        SPI2_DR8 = data[i];
    }
    spi_drain();
}

void ili9488_command(uint8_t cmd, const uint8_t *params, uint16_t n) {
    wait_idle();
    CS_LOW();
    DC_CMD();
    spi_send(&cmd, 1);
    if (n) {
        DC_DATA();
        spi_send(params, n);
    }
    CS_HIGH();
}

#define CMD(c, ...) do { static const uint8_t p_[] = {__VA_ARGS__}; ili9488_command(c, p_, sizeof(p_)); } while (0)

static void spi_init(void) {
    __HAL_RCC_GPIOB_CLK_ENABLE();
    __HAL_RCC_SPI2_CLK_ENABLE();
    __HAL_RCC_DMA1_CLK_ENABLE();

    GPIO_InitTypeDef gpio = {0};
    // Slowest edges: with 50 MHz edges the SPI bursts of each spectrum frame reached the RX-Q amplifier
    // (~10 Hz "galloping" ticks in the audio, +6 dB noise in Q) on the F103 board.
    gpio.Speed = GPIO_SPEED_FREQ_LOW;
    gpio.Pin = GPIO_PIN_13 | GPIO_PIN_15; // SCK, MOSI
    gpio.Mode = GPIO_MODE_AF_PP;
    gpio.Pull = GPIO_NOPULL;
    gpio.Alternate = GPIO_AF5_SPI2;
    HAL_GPIO_Init(GPIOB, &gpio);
    CS_HIGH();
    gpio.Pin = CS_PIN | DC_PIN;
    gpio.Mode = GPIO_MODE_OUTPUT_PP;
    gpio.Alternate = 0;
    HAL_GPIO_Init(GPIOB, &gpio);

    hspi2.Instance = SPI2;
    hspi2.Init.Mode = SPI_MODE_MASTER;
    hspi2.Init.Direction = SPI_DIRECTION_1LINE;
    hspi2.Init.DataSize = SPI_DATASIZE_8BIT;
    hspi2.Init.CLKPolarity = SPI_POLARITY_LOW;
    hspi2.Init.CLKPhase = SPI_PHASE_1EDGE;
    hspi2.Init.NSS = SPI_NSS_SOFT;
    hspi2.Init.BaudRatePrescaler = ILI9488_SPI_PRESCALER;
    hspi2.Init.FirstBit = SPI_FIRSTBIT_MSB;
    hspi2.Init.TIMode = SPI_TIMODE_DISABLE;
    hspi2.Init.CRCCalculation = SPI_CRCCALCULATION_DISABLE;
    hspi2.Init.CRCPolynomial = 7;
    hspi2.Init.CRCLength = SPI_CRC_LENGTH_DATASIZE;
    hspi2.Init.NSSPMode = SPI_NSS_PULSE_DISABLE;
    HAL_SPI_Init(&hspi2);

    hdma_tx.Instance = DMA1_Stream4;
    hdma_tx.Init.Channel = DMA_CHANNEL_0; // SPI2_TX
    hdma_tx.Init.Direction = DMA_MEMORY_TO_PERIPH;
    hdma_tx.Init.PeriphInc = DMA_PINC_DISABLE;
    hdma_tx.Init.MemInc = DMA_MINC_ENABLE;
    hdma_tx.Init.PeriphDataAlignment = DMA_PDATAALIGN_BYTE;
    hdma_tx.Init.MemDataAlignment = DMA_MDATAALIGN_BYTE;
    hdma_tx.Init.Mode = DMA_NORMAL;
    hdma_tx.Init.Priority = DMA_PRIORITY_LOW;
    hdma_tx.Init.FIFOMode = DMA_FIFOMODE_DISABLE;
    HAL_DMA_Init(&hdma_tx);
    hdma_tx.Instance->PAR = (uint32_t)&SPI2->DR;

    // Transmit-only on the single data line, then enable: from here the bytes are written to DR directly
    SPI2->CR1 |= SPI_CR1_BIDIOE;
    SPI2->CR2 |= SPI_CR2_TXDMAEN;
    __HAL_SPI_ENABLE(&hspi2);
}

void ili9488_set_format(ili9488_format_t f) {
    if (f != format) {
        uint8_t p = (uint8_t)f;
        ili9488_command(0x3A, &p, 1); // COLMOD: interface pixel format
        format = f;
    }
}

void ili9488_set_window(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1) {
    uint8_t col[] = {x0 >> 8, x0 & 0xFF, x1 >> 8, x1 & 0xFF};
    uint8_t row[] = {y0 >> 8, y0 & 0xFF, y1 >> 8, y1 & 0xFF};
    ili9488_command(0x2A, col, 4); // CASET
    ili9488_command(0x2B, row, 4); // PASET
    ili9488_command(0x2C, 0, 0);   // RAMWR: pixel data follows
}

// RAMWR data continues as long as D/C stays high, even across CS toggles (RAMWRC is not needed)
void ili9488_write_dma(const uint8_t *data, uint16_t len) {
    wait_idle();
    CS_LOW();
    DC_DATA();

    // Stream disabled and its flags cleared by ili9488_busy(): just point it at the data and go
    hdma_tx.Instance->M0AR = (uint32_t)data;
    hdma_tx.Instance->NDTR = len;
    dma_active = 1;
    __HAL_DMA_ENABLE(&hdma_tx);
}

void ili9488_write(const uint8_t *data, uint16_t len) {
    ili9488_write_dma(data, len);
    wait_idle();
}

void ili9488_init(void) {
    spi_init();

    ili9488_command(0x01, 0, 0); // SWRESET (the RESET pin is not driven)
    delay_ms(150);
    ili9488_command(0x11, 0, 0); // sleep out
    delay_ms(150);

    CMD(0xE0, 0x00, 0x03, 0x09, 0x08, 0x16, 0x0A, 0x3F, 0x78, 0x4C, 0x09, 0x0A, 0x08, 0x16, 0x1A, 0x0F); // gamma +
    CMD(0xE1, 0x00, 0x16, 0x19, 0x03, 0x0F, 0x05, 0x32, 0x45, 0x46, 0x04, 0x0E, 0x0D, 0x35, 0x37, 0x0F); // gamma -
    CMD(0xC0, 0x17, 0x15);       // power control 1
    CMD(0xC1, 0x41);             // power control 2
    CMD(0xC5, 0x00, 0x12, 0x80); // VCOM
#if ILI9488_LANDSCAPE
    CMD(0x36, 0x28);             // MADCTL: MV (row/column exchange) + BGR
#else
    CMD(0x36, 0x48);             // MADCTL: MX + BGR
#endif
    CMD(0x3A, ILI9488_RGB666);   // 18-bit pixels over SPI
    format = ILI9488_RGB666;
    CMD(0xB0, 0x00);             // interface mode: SDO not used
    CMD(0xB1, 0xA0);             // frame rate ~60 Hz
    CMD(0xB4, 0x02);             // 2-dot inversion
    CMD(0xB6, 0x02, 0x02, 0x3B); // display function
    CMD(0xE9, 0x00);             // set image function: 24-bit data bus off
    CMD(0xF7, 0xA9, 0x51, 0x2C, 0x82); // adjust control 3
    ili9488_command(0x29, 0, 0);         // display on
    delay_ms(20);
}

void ili9488_fill_rect(uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint8_t r, uint8_t g, uint8_t b) {
    static uint8_t chunk[64 * 3]; // only used at startup
    for (int i = 0; i < 64; i++) {
        chunk[3 * i] = r;
        chunk[3 * i + 1] = g;
        chunk[3 * i + 2] = b;
    }
    ili9488_set_format(ILI9488_RGB666);
    ili9488_set_window(x, y, x + w - 1, y + h - 1);
    for (uint32_t left = (uint32_t)w * h; left > 0;) {
        uint16_t n = left > 64 ? 64 : left;
        ili9488_write(chunk, n * 3);
        left -= n;
    }
}
