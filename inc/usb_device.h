/**
  ******************************************************************************
  * @file    usb_device.h
  * @brief   Header for usb_device.c
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2015 STMicroelectronics.
  * All rights reserved.
  *
  * This software is licensed under terms that can be found in the LICENSE file
  * in the root directory of this software component.
  * If no LICENSE file comes with this software, it is provided AS-IS.
  *
  ******************************************************************************
  */

#ifndef __USB_DEVICE_H
#define __USB_DEVICE_H
#ifdef __cplusplus
extern "C" {
#endif

#include "usbd_def.h"

#define DEVICE_FS  0U   /* PCD handle index of the full speed core (USB_OTG_FS) */

extern USBD_HandleTypeDef hUsbDeviceFS;

void MX_USB_Device_Init(void);

#ifdef __cplusplus
}
#endif

#endif /* __USB_DEVICE_H */
