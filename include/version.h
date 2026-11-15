#ifndef VERSION_H_
#define VERSION_H_

#include "pspCfg.h"

/*==========================================================================
 *
 *                          Pardakht Novin
 *
 *==========================================================================*/

#if PSP_SELECTED == PSP_PNA

#define PSP_CFG_APP_VERSIOIN                                                   \
    "09012606100R" // brand[09] model[02] date[2410] version[100] //105 -> 106

#define PSP_CFG_TMS_VERSION "1.2.0" // Stable

#define PNA_RELEASE_DATE "1405-02-02"

#define APPID "HWCS"

#define APPVERSION "2501221"

#define API_CHECK_UPDATES "/device/api/firmware/firmware_last_version"

#define API_RESULT_REPORT "/device/api/firmware/exec_result_report"

#define PSP_CFG_DEVICE_VENDOR "Trendit"

#define PSP_CFG_DEVICE_MODEL "T32G"

#endif

/*==========================================================================
 *
 *                          Pardakht Novin
 *
 *==========================================================================*/

/*==========================================================================
 *                               APP_VERSION
 *==========================================================================*/

#ifndef APP_VERSION
#define APP_VERSION PSP_CFG_APP_VERSIOIN
#endif

/*==========================================================================
 *                               TMS_VERSION
 *==========================================================================*/

#ifndef TMS_VERSION
#define TMS_VERSION PSP_CFG_TMS_VERSION
#endif

/*==========================================================================
 *                             DEVICE_VENDOR
 *==========================================================================*/

#ifndef DEVICE_VENDOR
#define DEVICE_VENDOR_NAME PSP_CFG_DEVICE_VENDOR
#endif

/*==========================================================================
 *                             DEVICE_MODEL
 *==========================================================================*/

#ifndef DEVICE_MODEL
#define DEVICE_MODEL PSP_CFG_DEVICE_MODEL
#endif

#endif
