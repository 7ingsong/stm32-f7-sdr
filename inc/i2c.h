#ifndef __I2C__
#define __I2C__
#include <stdint.h>

void I2C1_Init(void); // pins + 400 kHz on the HSI kernel clock: usable before and after clock_init()
// Blocking, with a short timeout; 0 = sent, 1 = no answer
int I2C_Write(uint8_t address, const uint8_t *data, uint16_t size);
int I2C_WriteByte(uint8_t address, uint8_t reg, uint8_t value);

#endif
