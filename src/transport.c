#include "transport.h"

#include "fifo.h"
#include "usb_device.h"
#include "usbd_cdc.h"
#include "stm32f7xx.h"

/*
 * Byte stream over the USB CDC data endpoints (OTG_FS, ST USB Device Library):
 *   TX: transport_send() -> usb_tx fifo -> one transfer of up to USB_TX_CHUNK bytes at a time; the class splits
 *       it into 64-byte packets (and adds the ZLP), the next transfer starts from the transfer-complete interrupt.
 *   RX: OUT packet -> usb_rx fifo -> transport_recv(). Flow control: the OUT endpoint is only re-armed (and so
 *       the host only gets to send more) while the fifo has room for a full packet; otherwise it NAKs.
 * The fifos are shared with the USB interrupt: the main-loop side touches them with interrupts off.
 */

static uint8_t usb_tx_buffer[USB_TX_FIFO_SIZE];
static uint8_t usb_rx_buffer[USB_RX_FIFO_SIZE];
static fifo_t usb_tx;
static fifo_t usb_rx;

static uint8_t tx_transfer[USB_TX_CHUNK]; // owned by the USB core while a transfer is in flight

static volatile int usb_configured;
static volatile int usb_transmitting;
static volatile int usb_rx_paused;

// Interrupts off (or in the USB interrupt): start the next transfer if the IN endpoint is free
static void tx_kick(void) {
    if (!usb_configured || usb_transmitting) {
        return;
    }
    int n = fifo_read(&usb_tx, tx_transfer, sizeof(tx_transfer));
    if (n > 0) {
        USBD_CDC_SetTxBuffer(&hUsbDeviceFS, tx_transfer, (uint32_t)n);
        if (USBD_CDC_TransmitPacket(&hUsbDeviceFS) == USBD_OK) {
            usb_transmitting = 1;
        } else {
            usb_tx.overflow += n; // class busy although we thought it idle: count the bytes as lost
        }
    }
}

/* ---- Called from usbd_cdc_if.c, in the USB interrupt ---- */

void transport_usb_configured(void) {
    usb_configured = 1;
    usb_transmitting = 0;
    usb_rx_paused = 0; // the class arms the OUT endpoint itself when the configuration is set
    // No tx_kick() here: USBD_CDC_Init() clears TxState after this callback, which would orphan a transfer
    // started now. Whatever is queued goes out with the next transport_send().
}

void transport_usb_deconfigured(void) {
    usb_configured = 0;
    usb_transmitting = 0;
}

void transport_usb_received(const uint8_t *buf, uint32_t n) {
    fifo_write(&usb_rx, buf, (int)n);
    if (fifo_get_free_space(&usb_rx) >= USB_RX_PACKET_SIZE) {
        USBD_CDC_ReceivePacket(&hUsbDeviceFS);
    } else {
        usb_rx_paused = 1; // transport_recv() re-arms once the parser has made room
    }
}

void transport_usb_transmitted(void) {
    usb_transmitting = 0;
    tx_kick();
}

/* ---- Main loop ---- */

void transport_init(void) {
    fifo_init(&usb_tx, usb_tx_buffer, sizeof(usb_tx_buffer));
    fifo_init(&usb_rx, usb_rx_buffer, sizeof(usb_rx_buffer));
    usb_configured = 0;
    usb_transmitting = 0;
    usb_rx_paused = 0;

    MX_USB_Device_Init();
}

void transport_send(uint8_t *data, int len) {
    __disable_irq();
    if (len > fifo_get_free_space(&usb_tx)) {
        /* Not enough room: drop this whole frame rather than letting
         * fifo_write() evict oldest bytes, which can land mid-frame and
         * corrupt an already-queued, not-yet-transmitted packet. */
        usb_tx.overflow += len;
    } else {
        fifo_write(&usb_tx, data, len);
        tx_kick();
    }
    __enable_irq();
}

int transport_recv(uint8_t *buf, int max_len) {
    __disable_irq();
    int n = fifo_read(&usb_rx, buf, max_len);
    if (usb_rx_paused && fifo_get_free_space(&usb_rx) >= USB_RX_PACKET_SIZE) {
        usb_rx_paused = 0;
        if (usb_configured) {
            USBD_CDC_ReceivePacket(&hUsbDeviceFS);
        }
    }
    __enable_irq();
    return n;
}

int transport_is_connected(void) { return usb_configured; }

uint32_t transport_get_rx_overflow(void) { return fifo_get_overflow(&usb_rx); }
uint32_t transport_get_tx_overflow(void) { return fifo_get_overflow(&usb_tx); }

uint32_t transport_get_rx_free_space(void) { return fifo_get_free_space(&usb_rx); }
uint32_t transport_get_tx_free_space(void) { return fifo_get_free_space(&usb_tx); }

uint32_t transport_get_rx_size(void) { return fifo_get_size(&usb_rx); }
uint32_t transport_get_tx_size(void) { return fifo_get_size(&usb_tx); }
