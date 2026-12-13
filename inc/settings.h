#ifndef _SETTINGS
#define _SETTINGS

/*
 * Settings kept in flash across power cycles: LO frequency, tuning step, volume, mic gain, mode (USB/LSB/AM and the
 * transmitter's sideband) and the TFT span. They live in the last flash sector (128K at 0x08060000), which the
 * firmware must not reach; `make upload` only erases the sectors it writes, so they survive reflashing too.
 *
 * Each save appends a 16-byte record (8192 fit); the newest valid one wins. Programming a record stalls the CPU
 * for well under a millisecond, but erasing the sector takes ~1 s: that is done only at boot, when it is nearly
 * full, before the audio starts. The radio mode (RX/TX/DX) is not saved: it always boots in RX.
 */

// Restore the saved settings (defaults if none); call after the clocks and before ui_init()
void settings_load(void);
// Saves once the settings have stayed unchanged for SETTINGS_SAVE_DELAY_MS; call from the main loop
void settings_poll(void);

#ifndef SETTINGS_SAVE_DELAY_MS
#define SETTINGS_SAVE_DELAY_MS 2000
#endif

#endif
