#include "deviceCheck.h"
#include "printer/printer.h"

typedef DeviceCheckResult (*DeviceCheckHandler)(void);

static DeviceCheckResult checkPrinter(void);

static const DeviceCheckHandler handlers[DEV_CHECK_COMP_COUNT] = {
    [DEV_CHECK_COMP_PRINTER] = checkPrinter,
};

static bool isSupported(DeviceCheckComponent component) {
    if ((unsigned int)component >= DEV_CHECK_COMP_COUNT) {
        return false;
    }

    return handlers[component] != NULL;
}

static DeviceCheckResult check(DeviceCheckComponent component) {
    DeviceCheckResult result = {.component = component,
                                .status    = DEV_CHECK_STAT_NOT_SUPPORTED,
                                .detail    = 0};

    if ((unsigned int)component >= DEV_CHECK_COMP_COUNT) {
        result.status = DEV_CHECK_STAT_ERROR;
        return result;
    }

    if (!isSupported(component)) {
        return result;
    }

    return handlers[component]();
}

static bool isReady(DeviceCheckComponent component) {
    return check(component).status == DEV_CHECK_STAT_READY;
}

static DeviceCheckResult checkPrinter(void) {
    Printer* dev = printer();

    PrinterStatus_t status = OOP_CALL(dev, getStatus, true);

    DeviceCheckResult result = {.component = DEV_CHECK_COMP_PRINTER,
                                .status    = DEV_CHECK_STAT_ERROR,
                                .detail    = status};

    switch (status) {
    case PRNT_STAT_READY:
        result.status = DEV_CHECK_STAT_READY;
        break;

    case PRNT_STAT_BUSY:
        OOP_CALL(dev, close);
        result.status = DEV_CHECK_STAT_BUSY;
        break;

    case PRNT_STAT_NO_PAPER:
    case PRNT_STAT_OVER_HEAT:
        OOP_CALL(dev, close);
        result.status = DEV_CHECK_STAT_NOT_READY;
        break;

    case PRNT_STAT_OTHER:
    default:
        result.status = DEV_CHECK_STAT_ERROR;
        OOP_CALL(dev, close);
        break;
    }

    return result;
}

const DeviceCheck* deviceCheck(void) {
    static const DeviceCheck obj = {
        .check = check, .isReady = isReady, .isSupported = isSupported};

    return &obj;
}