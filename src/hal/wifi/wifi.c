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

    if (st == WIFI_SCAN_UNDER_PROCESS)
        return;

    WifiEvent* ev = (WifiEvent*)createEvent(SM_EVENT_WIFI);

    if (ev == NULL) {
        LOG_ERROR("Wifi: cannot create scan event");
        return;
    }

    ev->type       = WIFI_EV_SCAN;
    ev->scanStatus = st;

    LOG_TRACE("Wifi: scan completed, status=%d, AP count=%u", (int)st,
              (unsigned)__wifi->apList.size);

    /* Critical: unregister BEFORE dispatch. */

    stopScanChecker();

    ev->generation = eventGeneration;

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

    LOG_TRACE("Wifi: connection completed, status=%d", (int)st);

    /* Critical: unregister BEFORE dispatch. */
    stopConnectChecker();

    ev->generation = eventGeneration;

    DISPATCH_EVENT(ev);
}

static uint32_t disconnectPollCount = 0;

static void checkWifiDisconnectResult(void) {
    disconnectPollCount++;

    if (disconnectPollCount == 1u || disconnectPollCount % 100u == 0u) {

        LOG_TRACE("Wifi: disconnect checker running, polls=%lu",
                  (unsigned long)disconnectPollCount);
    }

    bool disconnected = OOP_CALL(__wifi, isDisconnected);

    if (!disconnected)
        return;

    LOG_TRACE("Wifi: disconnection confirmed");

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

static WifiErr_t startScan(void) {

    if (isBusy())
        return WIFI_ERR_NOK;

    LOG_TRACE("Wifi: start scanning ...");

    WifiErr_t err = OOP_CALL(__wifi, hstartScan);

    if (err != WIFI_ERR_OK) {

        LOG_ERROR("Wifi: start scan failed, err=%d", (int)err);

        return err;
    }

    scanCheckerRegistered = true;

    getEventloop()->registerChecker(checkWifiScanResult);

    return WIFI_ERR_OK;
}

static WifiErr_t scanInBg(void) {

    if (isBusy())
        return WIFI_ERR_NOK;

    return OOP_CALL(__wifi, hstartScan);
}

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

    LOG_TRACE("Wifi: requesting disconnect");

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

    LOG_TRACE("Wifi: closing module, force=%d", (int)force);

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

    LOG_TRACE("Wifi: module closed");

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

    LOG_TRACE("Wifi: module recovered");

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