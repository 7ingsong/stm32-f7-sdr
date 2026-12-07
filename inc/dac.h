#ifndef _DAC
#define _DAC
#include <stdint.h>

#define DAC_N_SAMPLES 1024

void dac_init(void);
void dac_dispatch(void);
void dac_start(void);
void dac_stop(void);
void on_dac(uint32_t *buf, int n);

#endif
