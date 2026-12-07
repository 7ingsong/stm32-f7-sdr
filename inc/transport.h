#ifndef __TRANSPORT__
#define __TRANSPORT__
#include <stdint.h>

#define USB_TX_CHUNK 512      // max bytes per IN transfer (the class splits it into 64-byte packets)
#define USB_RX_PACKET_SIZE 64 // OUT endpoint max packet size

#define USB_RX_FIFO_SIZE (1024*3 + 1)
#define USB_TX_FIFO_SIZE (1024*3 + 1)

void transport_init(void); // fifos + USB device start
void transport_send(uint8_t* data, int len); // whole frame or nothing (counted as tx overflow)
int transport_recv(uint8_t* data, int max_len);
int transport_is_connected(void); // host has set the USB configuration
uint32_t transport_get_rx_overflow(void);
uint32_t transport_get_tx_overflow(void);

uint32_t transport_get_rx_free_space(void);
uint32_t transport_get_tx_free_space(void);

uint32_t transport_get_rx_size(void);
uint32_t transport_get_tx_size(void);

// USB interrupt side, called from usbd_cdc_if.c
void transport_usb_configured(void);
void transport_usb_deconfigured(void);
void transport_usb_received(const uint8_t *buf, uint32_t n);
void transport_usb_transmitted(void);

#endif
