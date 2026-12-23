#include "wifi.h"
#include "sys/sys.h"
#include "eventloop.h"
#include "eventAll.h"
#include "logger.h"
#include "error.h"

Wifi* __wifi;

#ifdef DEVICE_TRENDITT3RTOS
#include "t3Rtos/wifi_t3Rtos.h"

static void constructT3Rtos() {
    static WifiT3Rtos obj;
    __wifi = (Wifi*)&obj;
    OOP_CALL_CTOR(Wifi, __wifi);
    OOP_CALL_CTOR(WifiT3Rtos, &obj);
}

#endif

static bool scanCheckerRegistered       = false;
static bool connectCheckerRegistered    = false;
static bool disconnectCheckerRegistered = false;

static bool recoveryRequired = false;

static bool scanNotifyEnabled = false;

static uint32_t scanStartTick = 0u;
static uint32_t scanLogTick   = 0u;
static uint32_t scanPollCount = 0u;

#define WIFI_SCAN_LOG_INTERVAL_MS 2000U

static void checkWifiScanResult(void);
static void checkWifiConnectResult(void);
static void checkWifiDisconnectResult(void);

static uint32_t eventGeneration = 0U;

static uint32_t getEventGeneration(void) { return eventGeneration; }

static bool isBusy(void) {

    return scanCheckerRegistered || connectCheckerRegistered ||
           disconnectCheckerRegistered || recoveryRequired ||
           __wifi->scanSt == WIFI_SCAN_UNDER_PROCESS;
}

static void stopScanChecker(void) {

    if (!scanCheckerRegistered)
        return;

    scanCheckerRegistered = false;

    getEventloop()->unregisterChecker(checkWifiScanResult);
}

static void stopConnectChecker(void) {

    if (!connectCheckerRegistered)
        return;

    connectCheckerRegistered = false;

    getEventloop()->unregisterChecker(checkWifiConnectResult);
}

static void stopDisconnectChecker(void) {

    if (!disconnectCheckerRegistered)
        return;

    disconnectCheckerRegistered = false;

    getEventloop()->unregisterChecker(checkWifiDisconnectResult);
}

static WifiApList_t* getApList(void) { return &__wifi->apList; }

static void checkWifiScanResult(void) {

    WifiScanSt_t st = OOP_CALL(__wifi, hgetScanStatus);

    uint32_t now     = GET_TICK();
    uint32_t elapsed = (uint32_t)(now - scanStartTick);

    scanPollCount++;

    if (st == WIFI_SCAN_UNDER_PROCESS) {

        if (scanPollCount == 1u ||
            (uint32_t)(now - scanLogTick) >= WIFI_SCAN_LOG_INTERVAL_MS) {

            scanLogTick = now;

            LOG_WIFI("Wifi: scan pending, "
                     "elapsed=%lu, polls=%lu, "
                     "notify=%d, manual=%d",
                     (unsigned long)elapsed, (unsigned long)scanPollCount,
                     (int)scanNotifyEnabled, (int)__wifi->onUserSelection);
        }

        return;
    }

    LOG_WIFI("Wifi: scan completed, "
             "status=%d, AP count=%u, "
             "elapsed=%lu, polls=%lu, notify=%d",
             (int)st, (unsigned)__wifi->apList.size, (unsigned long)elapsed,
             (unsigned long)scanPollCount, (int)scanNotifyEnabled);

    if (!scanNotifyEnabled) {

        stopScanChecker();

        return;
    }

    WifiEvent* ev = (WifiEvent*)createEvent(SM_EVENT_WIFI);

    if (ev == NULL) {

        LOG_ERROR("Wifi: cannot create scan event");

        return;
    }

    ev->type       = WIFI_EV_SCAN;
    ev->scanStatus = st;
    ev->generation = eventGeneration;

    scanNotifyEnabled = false;

    stopScanChecker();

    LOG_WIFI("Wifi: dispatching scan event, "
             "status=%d, generation=%lu",
             (int)st, (unsigned long)eventGeneration);

    DISPATCH_EVENT(ev);
}

static void checkWifiConnectResult(void) {
    WifiConnectSt_t st = OOP_CALL(__wifi, getConnectStatus);

    if (st == WIFI_CONNECT_UNDER_PROCESS)
        return;

    WifiEvent* ev = (WifiEvent*)createEvent(SM_EVENT_WIFI);

    if (ev == NULL) {
        LOG_ERROR("Wifi: cannot create connect event");
        return;
    }

    ev->type          = WIFI_EV_CONNECT;
    ev->connectStatus = st;

    LOG_WIFI("Wifi: connection completed, status=%d", (int)st);

    /* Critical: unregister BEFORE dispatch. */
    stopConnectChecker();

    ev->generation = eventGeneration;

    DISPATCH_EVENT(ev);
}

static uint32_t disconnectPollCount = 0;

static void checkWifiDisconnectResult(void) {
    disconnectPollCount++;

    if (disconnectPollCount == 1u || disconnectPollCount % 100u == 0u) {

        LOG_WIFI("Wifi: disconnect checker running, polls=%lu",
                 (unsigned long)disconnectPollCount);
    }

    bool disconnected = OOP_CALL(__wifi, isDisconnected);

    if (!disconnected)
        return;

    LOG_WIFI("Wifi: disconnection confirmed");

    WifiEvent* ev = (WifiEvent*)createEvent(SM_EVENT_WIFI);

    if (ev == NULL) {
        LOG_ERROR("Wifi: cannot create disconnect event");
        return;
    }

    ev->type = WIFI_EV_DISCONNECT;

    stopDisconnectChecker();

    ev->generation = eventGeneration;

    DISPATCH_EVENT(ev);
}

static WifiErr_t startScanInternal(bool notify) {

    if (isBusy())
        return WIFI_ERR_NOK;

    LOG_WIFI("Wifi: starting scan, notify=%d", (int)notify);

    /*
     * Register the checker before starting the HAL operation.
     * Do not allocate resources unless we can monitor them.
     */
    EvLoopErr_t loopErr = getEventloop()->registerChecker(checkWifiScanResult);

    if (loopErr != EV_LOOP_OK) {

        LOG_ERROR("Wifi: cannot register scan checker");

        return WIFI_ERR_NOK;
    }

    scanCheckerRegistered = true;
    scanNotifyEnabled     = notify;

    scanStartTick = GET_TICK();
    scanLogTick   = scanStartTick;
    scanPollCount = 0u;

    WifiErr_t err = OOP_CALL(__wifi, hstartScan);

    if (err != WIFI_ERR_OK) {

        LOG_ERROR("Wifi: start scan failed, err=%d", (int)err);

        stopScanChecker();

        scanNotifyEnabled = false;

        return err;
    }

    return WIFI_ERR_OK;
}

static WifiErr_t startScan(void) { return startScanInternal(true); }

static WifiErr_t scanInBg(void) { return startScanInternal(false); }

static WifiErr_t connect(WifiApInfo_t* apinfo, char* password) {

    if (apinfo == NULL || password == NULL)
        return WIFI_ERR_INPUT;

    if (isBusy())
        return WIFI_ERR_NOK;

    WifiErr_t err = OOP_CALL(__wifi, hconnect, apinfo, password);

    if (err == WIFI_ERR_OK) {

        connectCheckerRegistered = true;

        getEventloop()->registerChecker(checkWifiConnectResult);
    }

    return err;
}

static WifiErr_t disconnect(void) {

    if (recoveryRequired || scanCheckerRegistered ||
        disconnectCheckerRegistered ||
        __wifi->scanSt == WIFI_SCAN_UNDER_PROCESS) {

        return WIFI_ERR_NOK;
    }

    LOG_WIFI("Wifi: requesting disconnect");

    WifiErr_t err = OOP_CALL(__wifi, hdisconnect);

    if (err != WIFI_ERR_OK) {

        LOG_ERROR("Wifi: disconnect request failed, err=%d", (int)err);

        return err;
    }

    stopConnectChecker();

    disconnectPollCount = 0u;

    disconnectCheckerRegistered = true;

    getEventloop()->registerChecker(checkWifiDisconnectResult);

    return WIFI_ERR_OK;
}

static WifiErr_t closeWifi(bool force) {

    /*
     * Do not interrupt an active scan yet.
     * The SDK may still own the scan buffer.
     */

    if (scanCheckerRegistered || __wifi->scanSt == WIFI_SCAN_UNDER_PROCESS) {

        LOG_WARN("Wifi: cannot close during active scan");

        return WIFI_ERR_NOK;
    }

    if (!force && isBusy())
        return WIFI_ERR_NOK;

    recoveryRequired = true;

    eventGeneration++;

    stopConnectChecker();
    stopDisconnectChecker();

    LOG_WIFI("Wifi: closing module, force=%d", (int)force);

    WifiErr_t err = OOP_CALL(__wifi, close);

    if (err != WIFI_ERR_OK) {

        LOG_ERROR("Wifi: module close failed=%d", (int)err);

        return err;
    }

    __wifi->scanSt      = WIFI_SCAN_FAILED;
    __wifi->apList.size = 0u;

    __wifi->signalStrength = WIFI_SIGNAL_DISCONNECT;

    disconnectPollCount = 0u;

    recoveryRequired = false;

    LOG_WIFI("Wifi: module closed");

    return WIFI_ERR_OK;
}

static WifiErr_t closeModule(void) { return closeWifi(false); }

static WifiErr_t recoverModule(void) {

    LOG_WARN("Wifi: recovering module");

    WifiErr_t err = closeWifi(true);

    if (err != WIFI_ERR_OK)
        return err;

    recoveryRequired = true;

    err = OOP_CALL(__wifi, open);

    if (err != WIFI_ERR_OK) {

        LOG_ERROR("Wifi: recovery open failed=%d", (int)err);

        return err;
    }

    recoveryRequired = false;

    LOG_WIFI("Wifi: module recovered");

    return WIFI_ERR_OK;
}

OOP_CTOR(Wifi) {
    memset(&self->vtable, 0, sizeof(self->vtable));
    self->getApList  = getApList;
    self->startScan  = startScan;
    self->connect    = connect;
    self->disconnect = disconnect;
    self->scanInBg   = scanInBg;

    self->isBusy        = isBusy;
    self->closeModule   = closeModule;
    self->recoverModule = recoverModule;

    self->scanSt = WIFI_SCAN_FAILED;

    self->signalStrength = WIFI_SIGNAL_DISCONNECT;

    self->getEventGeneration = getEventGeneration;

    self->onUserSelection = false;

    wifiEventRegister();
}

Wifi* wifi() {
    CALL_ONCE(
#ifdef DEVICE_TRENDITT3RTOS
        constructT3Rtos();
#else
#error Deivce wifi is undefined. Make sure correct device is chosen and its wifi driver is developed.
#endif
    );
    return __wifi;
}