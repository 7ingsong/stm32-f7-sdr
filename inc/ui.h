#ifndef _UI
#define _UI
#include <stdint.h>

/*
 * Front panel: the EC11 encoder. Frequency, mode and step are shown in the TFT header (spectrum.c).
 * Turn = tune the LO by the current step, short push = next step (10 Hz .. 1 MHz, then Vol, Mic and Mode: turning
 * sets the receiver volume or the transmitter's mic gain in ~3 dB steps, shown in percent of the range, or the
 * mode: clockwise USB -> LSB -> AM), long push = toggle RX/TX (from duplex: back to RX; duplex itself is set
 * with CMD_PTT).
 */

// Set to 1 if turning clockwise tunes down
#ifndef UI_ENCODER_REVERSE
#define UI_ENCODER_REVERSE 0
#endif

// Hold the encoder button this long to toggle RX/TX; it fires while still held
#ifndef UI_LONG_PRESS_MS
#define UI_LONG_PRESS_MS 700
#endif

uint32_t ui_get_frequency(void);  // the LO the user dialled (shown at once, retune follows within ~20 ms)
int ui_get_step(void);        // menu entry: tuning step index, then Vol, Mic, Mode (saved by settings.c)
void ui_set_step(int step);  // out of range: ignored
const char *ui_get_step_name(void); // the step, or "Vol 33%" / "Mic 50%" in the Vol / Mic entries

void ui_init(void);  // after clock_init() and iq_set_frequency()
void ui_poll(void);  // every main-loop pass

#endif
