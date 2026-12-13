#ifndef _SSB_RX
#define _SSB_RX
#include <stdint.h>

/*
 * Standalone SSB receiver on the I2S DAC: ADC I/Q (64 kHz) -> decimate to 8 kHz ->
 * complex band-pass 300..2800 Hz -> real part = audio -> resample to I2S (48913 Hz), both channels.
 * Mirror of ssb_tx.c; tune with the LO (CMD_SET_FREQ): a USB station sits 300..2800 Hz above it.
 * AM mode instead detects +-3 kHz around the LO synchronously (a PLL on the carrier): tune the LO to the carrier,
 * within ~+-40 Hz for a quick lock (the narrow TFT span shows it), +-300 Hz at most.
 */

// 0 = USB, 1 = LSB (which one is which also depends on the mixer's I/Q wiring)
#ifndef SSB_RX_LSB
#define SSB_RX_LSB 0
#endif

// Volume at boot (changeable with CMD_VOLUME): output = 16-bit audio sample * volume in the 24-bit I2S word.
// 8 puts a full-scale signal at -30 dBFS; each doubling is +6 dB, 0 mutes. Up to SSB_RX_VOLUME_MAX: above
// 256 only a weak signal gains, a strong one clips at full scale.
#define SSB_RX_VOLUME_MAX 4096
#ifndef SSB_RX_VOLUME_DEFAULT
#define SSB_RX_VOLUME_DEFAULT 16
#endif

// Queue n ADC DMA words (I low half-word, Q high); the buffer must stay valid until ssb_rx_poll() drained it.
// audio = 0: only decimate to the 8 kHz baseband for the narrow TFT spectrum (while transmitting), no audio
void ssb_rx_process_adc(const uint32_t *buf, int n, int audio);
// Demodulate the next small chunk of the queued block; call every main-loop pass
void ssb_rx_poll(void);

// Demodulator: USB, LSB, or synchronous AM (+-3 kHz around the LO); SSB_RX_LSB picks USB/LSB at boot.
// Use iq_set_sideband(), which keeps the transmitter in step
enum { SSB_RX_MODE_USB = 0, SSB_RX_MODE_LSB = 1, SSB_RX_MODE_AM = 2 };
void ssb_rx_set_mode(uint8_t mode); // larger values are clamped to AM
void ssb_rx_set_volume(uint16_t volume); // clamped to SSB_RX_VOLUME_MAX
uint16_t ssb_rx_get_volume(void);

#endif
