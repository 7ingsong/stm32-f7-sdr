#ifndef __UTILS__
#define __UTILS__
#include <stdint.h>

void clock_init(void);         // HSI -> 216 MHz PLL from the 8 MHz HSE (board.h)
void delay_ms(uint32_t ms);
uint32_t get_ticks_ms(void);   // HAL tick, 1 ms

#endif
