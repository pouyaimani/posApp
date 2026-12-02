#ifndef DCFG_H_
#define DCFG_H_

#include "device_config.h"

#define VENDOR_TRENDIT 0
#define VENDOR_OTHER   1

#define DEVICE_T3    0
#define DEVICE_OTHER 1

#define VENDOR VENDOR_TRENDIT
#define DEVICE DEVICE_T3

/*==========================================================================
 *                          VENDOR TRENDIT STARTS
 *==========================================================================*/

#if VENDOR == VENDOR_TRENDIT

#if DEVICE == DEVICE_T3
#define DEV_SIM_SLOT_NUM 2
#else
#define DEV_SIM_SLOT_NUM 0
#endif

#endif

/*==========================================================================
 *                         VENDOR TRENDIT ENDS
 *==========================================================================*/

/*====================
   Device related macros
 *====================*/

#define USER_DATA_ROOT_DIR "/mtd0/"

#endif