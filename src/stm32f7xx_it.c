#include "stm32f7xx_hal.h"

/*
 * Core exception handlers. Peripheral IRQ handlers live next to their drivers (adc.c, dac.c, i2s.c, ...);
 * the startup file gives every other vector a weak default.
 */

void NMI_Handler(void) {
}

void HardFault_Handler(void) {
    __BKPT(0);
    while (1) {
    }
}

void MemManage_Handler(void) {
    while (1) {
    }
}

void BusFault_Handler(void) {
    while (1) {
    }
}

void UsageFault_Handler(void) {
    while (1) {
    }
}

void SVC_Handler(void) {
}

void DebugMon_Handler(void) {
}

void PendSV_Handler(void) {
}

// HAL tick: HAL_Delay(), HAL timeouts and get_ticks_ms()
void SysTick_Handler(void) {
    HAL_IncTick();
}

#ifdef USE_FULL_ASSERT
void assert_failed(uint8_t *file, uint32_t line) {
    (void)file;
    (void)line;
    __BKPT(0);
    while (1) {
    }
}
#endif

extern PCD_HandleTypeDef hpcd_USB_OTG_FS; // usbd_conf.c

void OTG_FS_IRQHandler(void) {
    HAL_PCD_IRQHandler(&hpcd_USB_OTG_FS);
}
