#ifndef __USBD_CDC_IF_H
#define __USBD_CDC_IF_H

#include "usbd_cdc.h"

// CDC ACM class interface: connects the class driver to transport.c (which owns the byte fifos)
extern USBD_CDC_ItfTypeDef USBD_Interface_fops_FS;

#endif
