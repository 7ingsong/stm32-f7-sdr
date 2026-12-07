/**
  ******************************************************************************
  * @file    usb_device.c
  * @brief   USB Device library glue: stack handle, descriptors, class registration.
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

/* Includes ------------------------------------------------------------------*/
#include "usb_device.h"
#include "usbd_core.h"
#include "usbd_desc.h"
#include "usbd_cdc.h"
#include "usbd_cdc_if.h"

/* Exported variables --------------------------------------------------------*/
USBD_HandleTypeDef hUsbDeviceFS;

/* Private variables ---------------------------------------------------------*/
/* descriptors are defined in usbd_desc.c (CDC_Desc) */

/* USB stack setup failed: stop here, visible to a debugger */
static void usb_fail(void)
{
  __disable_irq();
  while (1)
  {
  }
}

/* Exported functions --------------------------------------------------------*/
void MX_USB_Device_Init(void)
{
  /* Init Device Library, add Supported Class and Start Device Process */
  if (USBD_Init(&hUsbDeviceFS, &CDC_Desc, DEVICE_FS) != USBD_OK)
  {
    usb_fail();
  }

  if (USBD_RegisterClass(&hUsbDeviceFS, USBD_CDC_CLASS) != USBD_OK)
  {
    usb_fail();
  }

  if (USBD_CDC_RegisterInterface(&hUsbDeviceFS, &USBD_Interface_fops_FS) != (uint8_t)USBD_OK)
  {
    usb_fail();
  }

  if (USBD_Start(&hUsbDeviceFS) != USBD_OK)
  {
    usb_fail();
  }
}
