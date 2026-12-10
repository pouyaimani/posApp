#ifndef DEVICE_CHECK_H_
#define DEVICE_CHECK_H_

#include "oop.h"
#include <stdbool.h>
#include <stdint.h>

typedef enum DeviceCheckComponent {
    DEV_CHECK_COMP_PRINTER = 0,
    DEV_CHECK_COMP_BATTERY,
    DEV_CHECK_COMP_NETWORK,
    DEV_CHECK_COMP_MAGSTRIPE,
    DEV_CHECK_COMP_ICC,
    DEV_CHECK_COMP_CONTACTLESS,
    DEV_CHECK_COMP_STORAGE,

    DEV_CHECK_COMP_COUNT
} DeviceCheckComponent;

typedef enum DeviceCheckStatus {
    DEV_CHECK_STAT_READY = 0,
    DEV_CHECK_STAT_NOT_READY,
    DEV_CHECK_STAT_BUSY,
    DEV_CHECK_STAT_ERROR,
    DEV_CHECK_STAT_NOT_SUPPORTED
} DeviceCheckStatus;

typedef struct DeviceCheckResult {
    DeviceCheckComponent component;
    DeviceCheckStatus    status;
    int32_t              detail;
} DeviceCheckResult;

typedef void (*DeviceCheckComplete)(DeviceCheckResult result, void* arg);

OOP_CLASS(DeviceCheck) {
    OOP_METHOD(DeviceCheckResult, check, DeviceCheckComponent component);

    OOP_METHOD(bool, isReady, DeviceCheckComponent component);

    OOP_METHOD(bool, isSupported, DeviceCheckComponent component);
};

const DeviceCheck* deviceCheck(void);

#define DEVICE_CHECK(comp) deviceCheck()->check(comp)

#define DEVICE_IS_READY(comp) deviceCheck()->isReady(comp)

#define DEVICE_IS_SUPPORTED(comp) deviceCheck()->isSupported(comp)

#endif