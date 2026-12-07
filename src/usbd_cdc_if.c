#include "usbd_cdc_if.h"
#include "usb_device.h"
#include "transport.h"

/*
 * CDC ACM class interface (after STM32_USB_Device_Library/Class/CDC/Src/usbd_cdc_if_template.c).
 * Everything here runs in the USB interrupt; data goes straight to transport.c.
 * OTG_FS works without DMA (the CPU copies every packet to/from the core's FIFO), so these buffers need no
 * D-cache maintenance.
 */

static uint8_t rx_packet[USB_RX_PACKET_SIZE];

// Only echoed back to the host (GET_LINE_CODING); the baud rate means nothing over USB
static USBD_CDC_LineCodingTypeDef linecoding = {115200, 0x00, 0x00, 0x08};

static int8_t CDC_Init_FS(void) {
    USBD_CDC_SetRxBuffer(&hUsbDeviceFS, rx_packet);
    transport_usb_configured();
    return USBD_OK;
}

static int8_t CDC_DeInit_FS(void) {
    transport_usb_deconfigured();
    return USBD_OK;
}

static int8_t CDC_Control_FS(uint8_t cmd, uint8_t *pbuf, uint16_t length) {
    (void)length;
    switch (cmd) {
        case CDC_SET_LINE_CODING:
            linecoding.bitrate = (uint32_t)(pbuf[0] | (pbuf[1] << 8) | (pbuf[2] << 16) | ((uint32_t)pbuf[3] << 24));
            linecoding.format = pbuf[4];
            linecoding.paritytype = pbuf[5];
            linecoding.datatype = pbuf[6];
            break;
        case CDC_GET_LINE_CODING:
            pbuf[0] = (uint8_t)(linecoding.bitrate);
            pbuf[1] = (uint8_t)(linecoding.bitrate >> 8);
            pbuf[2] = (uint8_t)(linecoding.bitrate >> 16);
            pbuf[3] = (uint8_t)(linecoding.bitrate >> 24);
            pbuf[4] = linecoding.format;
            pbuf[5] = linecoding.paritytype;
            pbuf[6] = linecoding.datatype;
            break;
        default: // SET_CONTROL_LINE_STATE (DTR/RTS) and the rest: nothing to do
            break;
    }
    return USBD_OK;
}

// OUT packet: transport.c stores it and re-arms the endpoint when there is room
static int8_t CDC_Receive_FS(uint8_t *buf, uint32_t *len) {
    transport_usb_received(buf, *len);
    return USBD_OK;
}

// IN transfer done (TxState already cleared by the class): start the next one
static int8_t CDC_TransmitCplt_FS(uint8_t *buf, uint32_t *len, uint8_t epnum) {
    (void)buf;
    (void)len;
    (void)epnum;
    transport_usb_transmitted();
    return USBD_OK;
}

USBD_CDC_ItfTypeDef USBD_Interface_fops_FS = {
    CDC_Init_FS,
    CDC_DeInit_FS,
    CDC_Control_FS,
    CDC_Receive_FS,
    CDC_TransmitCplt_FS,
};
