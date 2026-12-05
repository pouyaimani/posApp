#include <string.h>
#include <stdio.h>

#include "networkMgr.h"
#include "network/network.h"
#include "wifi/wifi.h"
#include "settings/settings.h"
#include "logger.h"
#include "wifiMgr/wifiPwdMgr.h"
#include "wifiMgr/wifiAutoConnector.h"

#include "cellular/cellular.h"
#include "eventloop.h"
#include "sys/sys.h"
#include "timer.h"

static NetworkMgr* __networkMgr;

typedef enum {
    NET_MGR_IDLE = 0,

    NET_MGR_WAIT_WIFI_DISCONNECT,
    NET_MGR_WAIT_WIFI_CONNECT,

    NET_MGR_WAIT_WIFI_HANDOFF,
    NET_MGR_WAIT_CELL_INIT,
    NET_MGR_WAIT_CELL_PPP

} NetMgrStage_t;

/*********************************************************/

static NetMgrStage_t stage = NET_MGR_IDLE;

static WifiApInfo_t requestedAp;

static char requestedPwd[WIFI_PM_PASSWORD_CAPACITY];

#define WIFI_HANDOFF_TIMEOUT 30000U

static SimCardSlot      requestedSlot;
static NetMgrCellDoneCb cellDoneCb;

static bool cellCheckerRegistered = false;
static bool previousWifiSelection = false;

static uint32_t wifiHandoffTick;

/*********************************************************/

static void saveCellularSettings(void) {

    if (settings()->terminal.netRoute == NET_ROUTE_CELLULAR &&
        settings()->terminal.preferredSimSlot == (uint8_t)requestedSlot) {

        return;
    }

    settings()->terminal.netRoute = NET_ROUTE_CELLULAR;

    settings()->terminal.preferredSimSlot = (uint8_t)requestedSlot;

    settings()->save();

    LOG_CELL("NetworkMgr: cellular settings saved, slot=%d",
             (int)requestedSlot);
}

static bool isBusy(void) { return stage != NET_MGR_IDLE; }

static NetMgrConnResult_t finishConnection(NetMgrConnResult_t result) {

    wifiPmSecureZero(requestedPwd, sizeof(requestedPwd));

    memset(&requestedAp, 0, sizeof(requestedAp));

    stage = NET_MGR_IDLE;

    LOG_TRACE("NetworkMgr: connection finished, result=%d", (int)result);

    return result;
}

static NetMgrScanResult_t startWifiScan(void) {

    if (isBusy()) {

        LOG_WARN("NetworkMgr: scan rejected, manager busy");

        return NET_MGR_SCAN_FAILED;
    }

    LOG_TRACE("NetworkMgr: preparing WiFi scan");

    Network* net = network();

    Result_t res = net->startInit(NET_ROUTE_WIFI);

    if (res.err != ERR_DSC_OK || net->getInitStatus() != NET_INIT_SUCCESS) {

        LOG_ERROR("NetworkMgr: WiFi init failed, err=%d", (int)res.err);

        return NET_MGR_SCAN_INIT_FAILED;
    }

    /*
     * Preserve the existing configured-route behavior.
     */
    settings()->terminal.netRoute = NET_ROUTE_WIFI;
    settings()->save();

    WifiScanSt_t status = OOP_CALL(wifi(), hgetScanStatus);

    LOG_TRACE("NetworkMgr: WiFi scan status=%d", (int)status);

    switch (status) {

    case WIFI_SCAN_UNDER_PROCESS:

        LOG_TRACE("NetworkMgr: WiFi scan already running");

        return NET_MGR_SCAN_PENDING;

    case WIFI_SCAN_SUCCEED:

        LOG_TRACE("NetworkMgr: WiFi scan results available");

        return NET_MGR_SCAN_READY;

    default:
        break;
    }

    WifiErr_t err = wifi()->startScan();

    if (err != WIFI_ERR_OK) {

        LOG_ERROR("NetworkMgr: WiFi scan failed, err=%d", (int)err);

        return NET_MGR_SCAN_FAILED;
    }

    LOG_TRACE("NetworkMgr: WiFi scan requested");

    return NET_MGR_SCAN_PENDING;
}

static bool saveWifiConnection(void) {

    Result_t res = network()->setRoute(NET_ROUTE_WIFI);

    if (res.err != ERR_DSC_OK) {

        LOG_ERROR("NetworkMgr: unable to set WiFi route");

        return false;
    }

    /* Save terminal configuration. */

    settings()->terminal.netRoute = NET_ROUTE_WIFI;

    snprintf(settings()->terminal.wfiSSID, sizeof(settings()->terminal.wfiSSID),
             "%s", requestedAp.essid);

    snprintf(settings()->terminal.wifiMac, sizeof(settings()->terminal.wifiMac),
             "%s", requestedAp.mac);

    settings()->terminal.wifiEnc = requestedAp.secMode;

    snprintf(settings()->terminal.wifiPwd, sizeof(settings()->terminal.wifiPwd),
             "%s", requestedPwd);

    settings()->save();

    /* Remember credentials for automatic connection. */

    if (wifiPwdMgr()->isReady()) {

        WifiPmAccessPoint ap = {0};

        ap.ssid     = requestedAp.essid;
        ap.bssid    = requestedAp.mac;
        ap.security = requestedAp.secMode;

        WifiPmResult result = wifiPwdMgr()->rememberSuccess(&ap, requestedPwd);

        if (result != WIFI_PM_OK) {

            LOG_WARN("NetworkMgr: password save failed=%d", (int)result);
        }

    } else {

        LOG_WARN("NetworkMgr: password manager not ready");
    }

    return true;
}

static NetMgrConnResult_t connectWifi(const WifiApInfo_t* ap,
                                      const char*         password) {

    if (isBusy() || network()->isInitializing()) {

        LOG_WARN("NetworkMgr: connection rejected, busy");

        return NET_MGR_CONN_BUSY;
    }

    WifiAutoConnector* ac = wifiAutoConnector();

    if (ac->isReady() && !ac->canHandoff()) {

        LOG_WARN("NetworkMgr: automatic WiFi is active");

        return NET_MGR_CONN_BUSY;
    }

    if (ap == NULL || password == NULL)
        return NET_MGR_CONN_FAILED;

    size_t pwdLen = strlen(password);

    if (pwdLen >= sizeof(requestedPwd) ||
        pwdLen >= sizeof(settings()->terminal.wifiPwd)) {

        LOG_ERROR("NetworkMgr: WiFi password too long");

        return NET_MGR_CONN_FAILED;
    }

    /*
     * Take ownership of the connection parameters.
     */
    requestedAp = *ap;

    memcpy(requestedPwd, password, pwdLen + 1U);

    LOG_TRACE("NetworkMgr: WiFi connection requested");

    stage = NET_MGR_WAIT_WIFI_DISCONNECT;

    wifi()->disconnect();

    return NET_MGR_CONN_PENDING;
}

static NetMgrConnResult_t handleWifiEvent(const WifiEvent* ev) {

    if (ev == NULL || !isBusy())
        return NET_MGR_CONN_IGNORED;

    switch (stage) {

    case NET_MGR_WAIT_WIFI_DISCONNECT: {

        if (ev->type != WIFI_EV_DISCONNECT)
            return NET_MGR_CONN_IGNORED;

        LOG_TRACE("NetworkMgr: WiFi disconnected");

        stage = NET_MGR_WAIT_WIFI_CONNECT;

        WifiErr_t err = wifi()->connect(&requestedAp, requestedPwd);

        if (err != WIFI_ERR_OK) {

            LOG_ERROR("NetworkMgr: connect request failed=%d", (int)err);

            return finishConnection(NET_MGR_CONN_FAILED);
        }

        LOG_TRACE("NetworkMgr: WiFi connect request accepted");

        return NET_MGR_CONN_PENDING;
    }

    case NET_MGR_WAIT_WIFI_CONNECT:

        if (ev->type != WIFI_EV_CONNECT)
            return NET_MGR_CONN_IGNORED;

        switch (ev->connectStatus) {

        case WIFI_CONNECT_SUCCEED:

            LOG_TRACE("NetworkMgr: WiFi connected");

            if (!saveWifiConnection())
                return finishConnection(NET_MGR_CONN_FAILED);

            return finishConnection(NET_MGR_CONN_SUCCESS);

        case WIFI_CONNECT_FAILED:

            LOG_ERROR("NetworkMgr: WiFi connection failed");

            return finishConnection(NET_MGR_CONN_FAILED);

        default:

            return NET_MGR_CONN_PENDING;
        }

    default:

        return NET_MGR_CONN_IGNORED;
    }
}

static void checkCellularConnection(void);

static void stopCellularChecker(void) {

    if (!cellCheckerRegistered)
        return;

    cellCheckerRegistered = false;

    getEventloop()->unregisterChecker(checkCellularConnection);
}

static void finishCellularConnection(NetMgrConnResult_t result,
                                     const CellSimInfo* simInfo) {

    stopCellularChecker();

    NetMgrCellDoneCb cb = cellDoneCb;

    cellDoneCb = NULL;

    if (sys()->module.wifi) {
        wifi()->onUserSelection = previousWifiSelection;
    }

    stage = NET_MGR_IDLE;

    LOG_TRACE("NetworkMgr: cellular finished, result=%d", (int)result);

    if (cb != NULL)
        cb(result, simInfo);
}

static void checkCellularConnection(void);

static void startCellularPPP(void) {

    stopCellularChecker();

    stage = NET_MGR_WAIT_CELL_PPP;

    CellErr_t err = cellular()->startPPPlogin(NULL, NULL, NULL, NULL);

    if (err != CELL_ERR_OK) {

        LOG_ERROR("NetworkMgr: PPP request rejected=%d", (int)err);

        finishCellularConnection(NET_MGR_CONN_FAILED, NULL);

        return;
    }

    LOG_CELL("NetworkMgr: PPP monitor requested");
}

static void startCellularInit(void) {

    Network*  net = network();
    Cellular* cel = cellular();

    SimCardSlot activeSlot;

    /* Reuse the initialized cellular module if possible. */

    if (!net->isInitializing() && !cel->isBusy() &&
        net->getInitStatus() == NET_INIT_SUCCESS &&
        cel->getOpenStatus() == CELL_OPEN_SUCCESS &&
        OOP_CALL(net, getRoute) == NET_ROUTE_CELLULAR &&
        cel->getActiveSlot(&activeSlot) == CELL_ERR_OK &&
        activeSlot == requestedSlot) {

        LOG_CELL("NetworkMgr: reusing cellular module, slot=%d",
                 (int)activeSlot);

        stage = NET_MGR_WAIT_CELL_INIT;

        return;
    }

    /* Prepare the requested SIM. */

    CellErr_t err = cel->prepareSim(requestedSlot);

    if (err != CELL_ERR_OK && err != CELL_ERR_PENDING) {

        LOG_ERROR("NetworkMgr: SIM preparation failed=%d", (int)err);

        finishCellularConnection(NET_MGR_CONN_FAILED, NULL);

        return;
    }

    /* Initialize the network. */

    Result_t res = net->startInit(NET_ROUTE_CELLULAR);

    if (res.err != ERR_DSC_OK) {

        LOG_ERROR("NetworkMgr: cellular init rejected=%d", (int)res.err);

        finishCellularConnection(NET_MGR_CONN_FAILED, NULL);

        return;
    }

    stage = NET_MGR_WAIT_CELL_INIT;

    LOG_TRACE("NetworkMgr: waiting for cellular init");
}

static void checkCellularConnection(void) {

    switch (stage) {

    case NET_MGR_WAIT_WIFI_HANDOFF: {

        WifiAutoConnector* ac = wifiAutoConnector();

        if (sys()->module.wifi && ac->isReady() && !ac->canHandoff()) {

            if ((uint32_t)(GET_TICK() - wifiHandoffTick) >=
                WIFI_HANDOFF_TIMEOUT) {

                LOG_ERROR("NetworkMgr: WiFi handoff timeout");

                finishCellularConnection(NET_MGR_CONN_FAILED, NULL);
            }

            return;
        }

        startCellularInit();

        break;
    }

    case NET_MGR_WAIT_CELL_INIT: {

        NetInitStatus_t status = network()->getInitStatus();

        if (status == NET_INIT_PENDING)
            return;

        if (status != NET_INIT_SUCCESS) {

            Result_t res = network()->getInitResult();

            LOG_ERROR("NetworkMgr: cellular init failed=%d", (int)res.err);

            finishCellularConnection(NET_MGR_CONN_FAILED, NULL);

            return;
        }

        LOG_CELL("NetworkMgr: cellular initialized");

        startCellularPPP();

        break;
    }

    default:

        stopCellularChecker();

        break;
    }
}

static NetMgrConnResult_t connectCellular(SimCardSlot      slot,
                                          NetMgrCellDoneCb cb) {

    if (!sys()->module.gprs)
        return NET_MGR_CONN_FAILED;

    Cellular* cel = cellular();

    if (isBusy() || network()->isInitializing()) {

        LOG_WARN("NetworkMgr: cellular request rejected, busy");

        return NET_MGR_CONN_BUSY;
    }

    if (cel->isBusy()) {

        if (cel->getOpenStatus() != CELL_OPEN_TIMEOUT) {

            LOG_WARN("NetworkMgr: cellular module busy");

            return NET_MGR_CONN_BUSY;
        }

        LOG_WARN("NetworkMgr: recovering from previous open timeout");
    }

    if (slot != SIM_SLOT_1 && slot != SIM_SLOT_2)
        return NET_MGR_CONN_FAILED;

    if (slot == SIM_SLOT_2 && DEV_SIM_SLOT_NUM < 2)
        return NET_MGR_CONN_FAILED;

    requestedSlot = slot;
    cellDoneCb    = cb;

    stage = NET_MGR_WAIT_WIFI_HANDOFF;

    /*
     * Prevent automatic WiFi operations from interfering.
     */
    if (sys()->module.wifi) {

        previousWifiSelection = wifi()->onUserSelection;

        wifi()->onUserSelection = true;

        WifiAutoConnector* ac = wifiAutoConnector();

        if (ac->isReady() && !ac->canHandoff()) {

            LOG_TRACE("NetworkMgr: waiting for WiFi handoff");

            ac->requestStop();
        }
    }

    wifiHandoffTick = GET_TICK();

    cellCheckerRegistered = true;

    getEventloop()->registerChecker(checkCellularConnection);

    LOG_CELL("NetworkMgr: cellular connection requested");

    return NET_MGR_CONN_PENDING;
}

static bool handleCellEvent(const CellEvent* ev) {

    if (ev == NULL || stage != NET_MGR_WAIT_CELL_PPP)
        return false;

    LOG_CELL("NetworkMgr: PPP result=%d", (int)ev->pppSt);

    switch (ev->pppSt) {

    case CELL_PPP_SUCCESS: {

        Cellular* cel = cellular();

        if (cel->isBusy()) {

            LOG_ERROR("NetworkMgr: SIM verification blocked, HAL busy");

            cel->invalidateActiveSlot();

            finishCellularConnection(NET_MGR_CONN_FAILED, NULL);

            break;
        }

        /* Verify active SIM. */

        SimCardSlot activeSlot;

        CellErr_t err = cel->refreshActiveSlot(&activeSlot);

        if (err != CELL_ERR_OK || activeSlot != requestedSlot) {

            LOG_ERROR("NetworkMgr: SIM verification failed");

            cel->invalidateActiveSlot();

            finishCellularConnection(NET_MGR_CONN_FAILED, NULL);

            break;
        }

        LOG_CELL("NetworkMgr: active SIM verified, slot=%d", (int)activeSlot);

        /* Populate cellular caches. */

        CellSimInfo        simInfo = {0};
        const CellSimInfo* info    = NULL;

        if (cel->refreshSimInfo() == CELL_ERR_OK &&
            cel->getCachedSimInfo(&simInfo) == CELL_ERR_OK) {

            info = &simInfo;
        }

        /*
         * Enable this after testing SIM info caching.
         */
        cel->refreshImei();

        saveCellularSettings();

        finishCellularConnection(NET_MGR_CONN_SUCCESS, info);

        break;
    }
    case CELL_PPP_TIMEOUT:
    case CELL_PPP_FAILURE:
    case CELL_PPP_INVALID:

        finishCellularConnection(NET_MGR_CONN_FAILED, NULL);

        break;

    default:
        return false;
    }

    return true;
}

/*********************************************************/

OOP_CTOR(NetworkMgr) {

    /* WiFi */
    self->startWifiScan   = startWifiScan;
    self->connectWifi     = connectWifi;
    self->handleWifiEvent = handleWifiEvent;

    /* Cellular */
    self->connectCellular = connectCellular;
    self->handleCellEvent = handleCellEvent;

    /* Common */
    self->isBusy = isBusy;
}

static void construct(void) {

    static NetworkMgr obj;

    __networkMgr = &obj;

    OOP_CALL_CTOR(NetworkMgr, __networkMgr);
}

NetworkMgr* networkMgr(void) {

    CALL_ONCE(construct(););

    return __networkMgr;
}