#ifndef _PERIPHERAL
#define _PERIPHERAL
#include <stdint.h>

#define ADC_N_SAMPLES 1024 // two halves of 512 I/Q pairs = 8 ms each

#define SAMPLE_RATE_HZ 64000 // ADC I/Q, DAC and mic sample rate: TIM2 TRGO

// TIM2 TRGO = the radio's 64 kHz sample clock, shared by the I/Q ADC, the DAC and the mic ADC
void sample_clock_init(void);  // idempotent; adc_init() calls it
void sample_clock_start(void); // after adc_start() / dac_start(): they begin on the same sample
void sample_clock_stop(void);

void adc_init(void);
void on_adc(uint32_t *, int);
void adc_dispatch(void);
void adc_start(void); // armed; runs once the sample clock starts
void adc_stop(void);

#endif
