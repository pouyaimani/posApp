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
#include "nth/nth.h"

#define WIFI_DRAIN_TIMEOUT_MS      15000U
#define WIFI_SCAN_TIMEOUT_MS       30000U
#define WIFI_SCAN_DRAIN_TIMEOUT_MS 15000U

static NetworkMgr* __networkMgr;

typedef enum {
    NET_MGR_IDLE = 0,

    NET_MGR_WAIT_WIFI_DISCONNECT,
    NET_MGR_WAIT_WIFI_CONNECT,

    NET_MGR_WAIT_WIFI_HANDOFF,
    NET_MGR_WAIT_CELL_INIT,
    NET_MGR_WAIT_CELL_PPP,
    NET_MGR_WAIT_SIM_INSPECTION,
    NET_MGR_DRAIN_WIFI_DISCONNECT,
    NET_MGR_DRAIN_WIFI_CONNECT,
    NET_MGR_RECOVER_WIFI,
    NET_MGR_WIFI_RECOVERY_FAILED,
    NET_MGR_WAIT_WIFI_SCAN,
    NET_MGR_DRAIN_WIFI_SCAN,

} NetMgrStage_t;

static NetMgrSimDoneCb simDoneCb = NULL;

static NetMgrWifiDoneCb wifiDoneCb = NULL;

static void checkSimInspection(void);

/*********************************************************/

static NetMgrStage_t stage = NET_MGR_IDLE;

static WifiApInfo_t requestedAp;

static char requestedPwd[WIFI_PM_PASSWORD_CAPACITY];

#define WIFI_HANDOFF_TIMEOUT 30000U

static SimCardSlot      requestedSlot;
static NetMgrCellDoneCb cellDoneCb;
static bool             simFallbackAllowed = false;

static bool cellCheckerRegistered = false;
static bool previousWifiSelection = false;

static bool simInspectionFallbackAllowed = false;

static bool simInspectionAuto = false;

static NetMgrSimProgressCb cellProgressCb = NULL;

static NetMgrSimProgressCb simProgressCb = NULL;

static uint32_t wifiHandoffTick;

#define WIFI_DISCONNECT_TIMEOUT_MS 10000U
#define WIFI_CONNECT_TIMEOUT_MS    30000U

static uint32_t wifiOperationTick;

static bool wifiCheckerRegistered = false;

static void checkWifiTimeout(void);
static void stopWifiChecker(void);
static void startWifiChecker(void);

/*********************************************************/

static bool isBusy(void);

static bool canModifyNetwork(void) {

    return !isBusy() && !nth()->isNetworkInUse();
}

static CellErr_t identifyActiveSim(void) {

    Cellular* cel = cellular();

    SimCardSlot activeSlot;

    /* Use the existing verified slot if available. */

    CellErr_t err = cel->getActiveSlot(&activeSlot);

    if (err != CELL_ERR_OK) {

        err = cel->refreshActiveSlot(&activeSlot);

        if (err != CELL_ERR_OK)
            return err;
    }

    if (activeSlot != requestedSlot) {

        LOG_ERROR("NetworkMgr: SIM mismatch, "
                  "active=%d, requested=%d",
                  (int)activeSlot, (int)requestedSlot);

        cel->invalidateActiveSlot();

        return CELL_ERR_SIM_ERROR;
    }

    LOG_CELL("NetworkMgr: active SIM verified, slot=%d", (int)activeSlot);

    if (cel->refreshSimInfo() == CELL_ERR_OK) {

        cel->cacheSimInspection(activeSlot, true);

    } else {

        LOG_WARN("NetworkMgr: SIM information unavailable");
    }

    cel->refreshImei();

    return CELL_ERR_OK;
}

static bool isCellularConnected(SimCardSlot slot) {

    Network*  net = network();
    Cellular* cel = cellular();

    SimCardSlot activeSlot;

    if (net->isInitializing() || cel->isBusy() ||
        net->getInitStatus() != NET_INIT_SUCCESS ||
        cel->getOpenStatus() != CELL_OPEN_SUCCESS ||
        OOP_CALL(net, getRoute) != NET_ROUTE_CELLULAR ||
        cel->getActiveSlot(&activeSlot) != CELL_ERR_OK || activeSlot != slot) {

        return false;
    }

    return OOP_CALL(cel, getPPPstatus) == CELL_PPP_SUCCESS;
}

static NetMgrReadiness_t checkReadiness(void) {

    Network* net = network();

    if (isBusy() || net->isInitializing())
        return NET_MGR_BUSY;

    NetRoute_t route = settings()->terminal.netRoute;

    switch (route) {

    case NET_ROUTE_CELLULAR: {

        if (!sys()->module.gprs)
            return NET_MGR_UNSUPPORTED;

        Cellular* cel = cellular();

        if (cel->isBusy()) {

            if (cel->getOpenStatus() == CELL_OPEN_TIMEOUT)
                return NET_MGR_NOT_READY;

            return NET_MGR_BUSY;
        }

        SimCardSlot slot = (SimCardSlot)settings()->terminal.preferredSimSlot;

        if (isCellularConnected(slot))
            return NET_MGR_READY;

        return NET_MGR_NOT_READY;
    }

    case NET_ROUTE_WIFI: {

        if (!sys()->module.wifi)
            return NET_MGR_UNSUPPORTED;

        WifiAutoConnector* ac = wifiAutoConnector();

        if (ac->isReady() && !ac->canHandoff())
            return NET_MGR_BUSY;

        if (OOP_CALL(net, getRoute) != NET_ROUTE_WIFI)
            return NET_MGR_NOT_READY;

        if (OOP_CALL(wifi(), getConnectStatus) == WIFI_CONNECT_SUCCEED) {

            return NET_MGR_READY;
        }

        return NET_MGR_NOT_READY;
    }

    default:
        return NET_MGR_UNSUPPORTED;
    }
}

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

static void finishWifiScan(void) {
    stopWifiChecker();

    stage = NET_MGR_IDLE;

    LOG_NETMGR("NetworkMgr: WiFi scan finished");
}

static NetMgrConnResult_t finishConnection(NetMgrConnResult_t result) {

    stopWifiChecker();

    NetMgrWifiDoneCb cb = wifiDoneCb;

    wifiDoneCb = NULL;

    wifiPmSecureZero(requestedPwd, sizeof(requestedPwd));

    memset(&requestedAp, 0, sizeof(requestedAp));

    stage = NET_MGR_IDLE;

    LOG_NETMGR("NetworkMgr: WiFi connection finished, result=%d", (int)result);

    if (cb != NULL)
        cb(result);

    return result;
}

static NetMgrScanResult_t startWifiScan(void) {

    if (isBusy() || network()->isInitializing()) {

        LOG_WARN("NetworkMgr: scan rejected, "
                 "stage=%d, "
                 "networkInitializing=%d, "
                 "wifiBusy=%d, "
                 "scanStatus=%d, "
                 "checkerRegistered=%d",
                 (int)stage, (int)network()->isInitializing(),
                 (int)wifi()->isBusy(), (int)wifi()->scanSt,
                 (int)wifiCheckerRegistered);

        return NET_MGR_SCAN_FAILED;
    }

    Wifi*    wf  = wifi();
    Network* net = network();

    if (wf->isBusy()) {

        LOG_WARN("NetworkMgr: WiFi HAL busy");

        return NET_MGR_SCAN_FAILED;
    }

    LOG_NETMGR("NetworkMgr: preparing WiFi scan");

    /* Initialize only when necessary. */

    if (net->getInitStatus() != NET_INIT_SUCCESS ||
        OOP_CALL(net, getRoute) != NET_ROUTE_WIFI) {

        if (sys()->module.gprs) {

            LOG_NETMGR("NetworkMgr: cellular busy=%d, open status=%d",
                       (int)cellular()->isBusy(),
                       (int)cellular()->getOpenStatus());
        }

        LOG_NETMGR("NetworkMgr: network initializing=%d, manager busy=%d",
                   (int)net->isInitializing(), (int)isBusy());

        Result_t res = net->startInit(NET_ROUTE_WIFI);

        if (res.err != ERR_DSC_OK || net->getInitStatus() != NET_INIT_SUCCESS) {

            LOG_ERROR("NetworkMgr: WiFi init failed, err=%d", (int)res.err);

            return NET_MGR_SCAN_INIT_FAILED;
        }
    }

    /* Preserve existing configured-route behavior. */

    if (settings()->terminal.netRoute != NET_ROUTE_WIFI) {

        settings()->terminal.netRoute = NET_ROUTE_WIFI;

        settings()->save();
    }

    /* Always request a fresh scan. */

    stage = NET_MGR_WAIT_WIFI_SCAN;

    WifiErr_t err = wf->startScan();

    if (err != WIFI_ERR_OK) {
        LOG_ERROR("NetworkMgr: WiFi scan failed, err=%d", (int)err);

        stage = NET_MGR_IDLE;

        return NET_MGR_SCAN_FAILED;
    }

    startWifiChecker();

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

static NetMgrConnResult_t
connectWifi(const WifiApInfo_t* ap, const char* password, NetMgrWifiDoneCb cb) {

    if (isBusy() || network()->isInitializing() || wifi()->isBusy()) {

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

    LOG_NETMGR("NetworkMgr: WiFi connection requested");

    wifiDoneCb = cb;

    stage = NET_MGR_WAIT_WIFI_DISCONNECT;

    startWifiChecker();

    WifiErr_t err = wifi()->disconnect();

    if (err != WIFI_ERR_OK) {

        LOG_ERROR("NetworkMgr: disconnect rejected=%d", (int)err);

        /*
         * Request was rejected immediately.
         * Caller handles the returned result.
         */

        wifiDoneCb = NULL;

        return finishConnection(NET_MGR_CONN_FAILED);
    }

    return NET_MGR_CONN_PENDING;
}

static NetMgrConnResult_t handleWifiEvent(const WifiEvent* ev) {

    if (ev == NULL)
        return NET_MGR_CONN_IGNORED;

    switch (stage) {

    case NET_MGR_WAIT_WIFI_DISCONNECT: {

        if (ev->type != WIFI_EV_DISCONNECT)
            return NET_MGR_CONN_IGNORED;

        stage = NET_MGR_WAIT_WIFI_CONNECT;

        wifiOperationTick = GET_TICK();

        WifiErr_t err = wifi()->connect(&requestedAp, requestedPwd);

        if (err != WIFI_ERR_OK)
            return finishConnection(NET_MGR_CONN_FAILED);

        return NET_MGR_CONN_PENDING;
    }

    case NET_MGR_WAIT_WIFI_CONNECT:

        if (ev->type != WIFI_EV_CONNECT)
            return NET_MGR_CONN_IGNORED;

        switch (ev->connectStatus) {

        case WIFI_CONNECT_SUCCEED:

            if (!saveWifiConnection())
                return finishConnection(NET_MGR_CONN_FAILED);

            return finishConnection(NET_MGR_CONN_SUCCESS);

        case WIFI_CONNECT_FAILED:

            return finishConnection(NET_MGR_CONN_FAILED);

        default:

            return NET_MGR_CONN_PENDING;
        }

    case NET_MGR_DRAIN_WIFI_DISCONNECT:

        if (ev->type != WIFI_EV_DISCONNECT)
            return NET_MGR_CONN_IGNORED;

        LOG_NETMGR("NetworkMgr: delayed WiFi disconnect received");

        return finishConnection(NET_MGR_CONN_TIMEOUT);

    case NET_MGR_DRAIN_WIFI_CONNECT:

        if (ev->type != WIFI_EV_CONNECT)
            return NET_MGR_CONN_IGNORED;

        switch (ev->connectStatus) {

        case WIFI_CONNECT_SUCCEED:
        case WIFI_CONNECT_FAILED: {

            LOG_NETMGR("NetworkMgr: delayed WiFi connection result");

            stage = NET_MGR_DRAIN_WIFI_DISCONNECT;

            wifiOperationTick = GET_TICK();

            WifiErr_t err = wifi()->disconnect();

            if (err != WIFI_ERR_OK) {

                LOG_ERROR("NetworkMgr: drain disconnect failed=%d", (int)err);

                stage = NET_MGR_RECOVER_WIFI;
            }

            return NET_MGR_CONN_PENDING;
        }

        default:
            return NET_MGR_CONN_PENDING;
        }
    case NET_MGR_RECOVER_WIFI:
    case NET_MGR_WIFI_RECOVERY_FAILED:

        if (ev->type == WIFI_EV_CONNECT || ev->type == WIFI_EV_DISCONNECT) {

            LOG_NETMGR("NetworkMgr: ignoring WiFi event during recovery");

            return NET_MGR_CONN_PENDING;
        }

        return NET_MGR_CONN_IGNORED;
    case NET_MGR_WAIT_WIFI_SCAN:

        if (ev->type != WIFI_EV_SCAN)
            return NET_MGR_CONN_IGNORED;

        if (ev->scanStatus == WIFI_SCAN_UNDER_PROCESS)
            return NET_MGR_CONN_IGNORED;

        LOG_NETMGR("NetworkMgr: WiFi scan completed, status=%d",
                   (int)ev->scanStatus);

        finishWifiScan();

        /*
         * Allow the UI state to receive the scan result.
         */
        return NET_MGR_CONN_IGNORED;

    case NET_MGR_DRAIN_WIFI_SCAN:

        if (ev->type != WIFI_EV_SCAN)
            return NET_MGR_CONN_IGNORED;

        if (ev->scanStatus == WIFI_SCAN_UNDER_PROCESS)
            return NET_MGR_CONN_IGNORED;

        LOG_NETMGR("NetworkMgr: delayed WiFi scan result received");

        finishWifiScan();

        /*
         * Consume the delayed event.
         */
        return NET_MGR_CONN_PENDING;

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

    cellDoneCb         = NULL;
    cellProgressCb     = NULL;
    simFallbackAllowed = false;

    if (sys()->module.wifi) {
        wifi()->onUserSelection = previousWifiSelection;
    }

    stage = NET_MGR_IDLE;

    LOG_NETMGR("NetworkMgr: cellular finished, result=%d", (int)result);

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

    if (cellProgressCb != NULL)
        cellProgressCb(requestedSlot);

    cel->cacheSimInspection(requestedSlot, false);

    CellErr_t err = cel->prepareSim(requestedSlot);

    if (err != CELL_ERR_OK && err != CELL_ERR_PENDING) {

        LOG_ERROR("NetworkMgr: SIM preparation failed=%d", (int)err);

        finishCellularConnection(NET_MGR_CONN_FAILED, NULL);

        return;
    }

    uint32_t tick = GET_TICK();

    SimStatus_t simStatus = OOP_CALL(cel, getSimStatus, requestedSlot);

    LOG_NETMGR("NetworkMgr: pre-init SIM check, "
               "slot=%d, status=%d, elapsed=%lu ms",
               (int)requestedSlot, (int)simStatus,
               (unsigned long)(GET_TICK() - tick));

    /* Initialize the network. */

    Result_t res = net->startInit(NET_ROUTE_CELLULAR);

    if (res.err != ERR_DSC_OK) {

        LOG_ERROR("NetworkMgr: cellular init rejected=%d", (int)res.err);

        finishCellularConnection(NET_MGR_CONN_FAILED, NULL);

        return;
    }

    stage = NET_MGR_WAIT_CELL_INIT;

    LOG_NETMGR("NetworkMgr: waiting for cellular init");
}

static bool tryAlternativeSim(void) {

    if (!simFallbackAllowed)
        return false;

    if (DEV_SIM_SLOT_NUM < 2)
        return false;

    Cellular* cel = cellular();

    if (cel->getOpenStatus() != CELL_OPEN_TIMEOUT)
        return false;

    CellOpenReason_t reason = cel->getOpenReason();

    if (reason != CELL_OPEN_REASON_SIM_DETECT_TIMEOUT &&
        reason != CELL_OPEN_REASON_MODULE_TIMEOUT) {

        return false;
    }

    /* Allow only one fallback attempt. */
    simFallbackAllowed = false;

    SimCardSlot previousSlot = requestedSlot;

    requestedSlot = requestedSlot == SIM_SLOT_1 ? SIM_SLOT_2 : SIM_SLOT_1;

    LOG_NETMGR("NetworkMgr: SIM fallback, slot=%d -> %d, reason=%d",
               (int)previousSlot, (int)requestedSlot, (int)reason);

    startCellularInit();

    return true;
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

            Cellular* cel = cellular();

            /*
             * Retry using the alternative SIM before
             * completing the connection operation.
             */
            if (tryAlternativeSim())
                return;

            if (cel->getOpenStatus() == CELL_OPEN_TIMEOUT) {

                LOG_NETMGR("NetworkMgr: cellular open reason=%d",
                           (int)cel->getOpenReason());

                LOG_NETMGR("NetworkMgr: closing cellular after timeout");

                CellErr_t err = cel->closeModule();

                if (err != CELL_ERR_OK) {

                    LOG_ERROR("NetworkMgr: cellular cleanup failed=%d",
                              (int)err);

                } else {

                    LOG_NETMGR("NetworkMgr: cellular cleanup successful");
                }

                LOG_NETMGR("NetworkMgr: cellular busy=%d, open status=%d",
                           (int)cel->isBusy(), (int)cel->getOpenStatus());
            }

            finishCellularConnection(NET_MGR_CONN_FAILED, NULL);

            return;
        }

        LOG_CELL("NetworkMgr: cellular initialized");

        CellErr_t err = identifyActiveSim();

        if (err != CELL_ERR_OK) {

            LOG_WARN("NetworkMgr: early SIM identification failed=%d",
                     (int)err);
        }

        startCellularPPP();

        break;
    }

    default:

        stopCellularChecker();

        break;
    }
}

static NetMgrConnResult_t
connectCellularInternal(SimCardSlot slot, NetMgrCellDoneCb cb,
                        bool allowFallback, NetMgrSimProgressCb progressCb) {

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

    requestedSlot      = slot;
    cellDoneCb         = cb;
    cellProgressCb     = progressCb;
    simFallbackAllowed = allowFallback && DEV_SIM_SLOT_NUM >= 2;

    stage = NET_MGR_WAIT_WIFI_HANDOFF;

    /*
     * Prevent automatic WiFi operations from interfering.
     */
    if (sys()->module.wifi) {

        previousWifiSelection = wifi()->onUserSelection;

        wifi()->onUserSelection = true;

        WifiAutoConnector* ac = wifiAutoConnector();

        if (ac->isReady() && !ac->canHandoff()) {

            LOG_NETMGR("NetworkMgr: waiting for WiFi handoff");

            ac->requestStop();
        }
    }

    wifiHandoffTick = GET_TICK();

    cellCheckerRegistered = true;

    getEventloop()->registerChecker(checkCellularConnection);

    LOG_CELL("NetworkMgr: cellular connection requested");

    return NET_MGR_CONN_PENDING;
}

static NetMgrConnResult_t connectCellular(SimCardSlot      slot,
                                          NetMgrCellDoneCb cb) {

    return connectCellularInternal(slot, cb, false, NULL);
}

static NetMgrConnResult_t connectCellularAuto(NetMgrCellDoneCb    cb,
                                              NetMgrSimProgressCb progressCb) {

    SimCardSlot slot = (SimCardSlot)settings()->terminal.preferredSimSlot;

    if (slot != SIM_SLOT_1 && slot != SIM_SLOT_2)
        slot = SIM_SLOT_1;

    if (slot == SIM_SLOT_2 && DEV_SIM_SLOT_NUM < 2)
        slot = SIM_SLOT_1;

    return connectCellularInternal(slot, cb, true, progressCb);
}

static bool handleCellEvent(const CellEvent* ev) {

    if (ev == NULL || stage != NET_MGR_WAIT_CELL_PPP)
        return false;

    LOG_CELL("NetworkMgr: PPP result=%d", (int)ev->pppSt);

    switch (ev->pppSt) {

    case CELL_PPP_SUCCESS: {

        Cellular* cel = cellular();

        if (cel->isBusy()) {

            cel->invalidateActiveSlot();

            finishCellularConnection(NET_MGR_CONN_FAILED, NULL);

            break;
        }

        /* Verify the SIM again if early identification failed.
         * Populate any information missing from the cache.
         */

        CellErr_t err = identifyActiveSim();

        if (err != CELL_ERR_OK) {

            finishCellularConnection(NET_MGR_CONN_FAILED, NULL);

            break;
        }

        CellSimInfo simInfo = {0};

        const CellSimInfo* info = NULL;

        if (cel->getCachedSimInfo(&simInfo) == CELL_ERR_OK)
            info = &simInfo;

        cel->cacheSimInspection(requestedSlot, true);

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

#define CELL_MAINTAIN_INTERVAL_MS 30000U

static NetMgrConnResult_t maintainCellular(NetMgrCellDoneCb cb) {

    static uint32_t lastCheck = 0;
    static bool     checked   = false;

    if (!sys()->module.gprs ||
        settings()->terminal.netRoute != NET_ROUTE_CELLULAR) {

        return NET_MGR_CONN_IGNORED;
    }

    Network*  net = network();
    Cellular* cel = cellular();

    uint32_t now = GET_TICK();

    if (isBusy() || net->isInitializing()) {

        lastCheck = now;
        checked   = true;

        return NET_MGR_CONN_BUSY;
    }

    /* Avoid frequent modem queries and connection retries. */

    if (checked && (uint32_t)(now - lastCheck) < CELL_MAINTAIN_INTERVAL_MS) {

        return NET_MGR_CONN_IGNORED;
    }

    lastCheck = now;
    checked   = true;

    SimCardSlot slot = (SimCardSlot)settings()->terminal.preferredSimSlot;

    if (slot != SIM_SLOT_1 && slot != SIM_SLOT_2)
        return NET_MGR_CONN_FAILED;

    if (slot == SIM_SLOT_2 && DEV_SIM_SLOT_NUM < 2)
        return NET_MGR_CONN_FAILED;

    /* Allow recovery after module opening timeout. */

    if (cel->isBusy() && cel->getOpenStatus() != CELL_OPEN_TIMEOUT) {

        return NET_MGR_CONN_BUSY;
    }

    if (isCellularConnected(slot))
        return NET_MGR_CONN_IGNORED;

    LOG_CELL("NetworkMgr: cellular reconnect required, slot=%d", (int)slot);

    return connectCellular(slot, cb);
}

static bool startSimInspectionAttempt(void) {

    Cellular* cel = cellular();

    if (simProgressCb != NULL)
        simProgressCb(requestedSlot);

    cel->cacheSimInspection(requestedSlot, false);

    CellErr_t err = cel->prepareSim(requestedSlot);

    if (err != CELL_ERR_OK && err != CELL_ERR_PENDING) {

        LOG_ERROR("NetworkMgr: SIM preparation failed=%d", (int)err);

        return false;
    }

    err = cel->startOpen();

    if (err != CELL_ERR_OK && err != CELL_ERR_PENDING) {

        LOG_ERROR("NetworkMgr: SIM inspection open failed=%d", (int)err);

        return false;
    }

    LOG_NETMGR("NetworkMgr: SIM inspection started, slot=%d",
               (int)requestedSlot);

    return true;
}

static void finishSimInspection(NetMgrSimResult_t result) {

    getEventloop()->unregisterChecker(checkSimInspection);

    CellErr_t err = cellular()->closeModule();

    if (err != CELL_ERR_OK) {

        LOG_ERROR("NetworkMgr: cellular close failed=%d", (int)err);

        result = NET_MGR_SIM_FAILED;
    }

    /* Persist the detected SIM without changing route. */

    if (result == NET_MGR_SIM_DETECTED && simInspectionAuto &&
        settings()->terminal.preferredSimSlot != requestedSlot) {

        settings()->terminal.preferredSimSlot = requestedSlot;

        settings()->save();

        LOG_NETMGR("NetworkMgr: preferred SIM updated, slot=%d",
                   (int)requestedSlot);
    }

    NetMgrSimDoneCb cb = simDoneCb;

    simDoneCb                    = NULL;
    simProgressCb                = NULL;
    simInspectionFallbackAllowed = false;
    simInspectionAuto            = false;

    stage = NET_MGR_IDLE;

    LOG_NETMGR("NetworkMgr: SIM inspection finished, result=%d", (int)result);

    if (cb != NULL)
        cb(result);
}

static void handleUnknownSimInspection(void) {

    if (!simInspectionFallbackAllowed) {

        finishSimInspection(NET_MGR_SIM_UNKNOWN);

        return;
    }

    simInspectionFallbackAllowed = false;

    SimCardSlot previousSlot = requestedSlot;

    requestedSlot = requestedSlot == SIM_SLOT_1 ? SIM_SLOT_2 : SIM_SLOT_1;

    LOG_NETMGR("NetworkMgr: SIM inspection fallback, "
               "slot=%d -> %d, reason=%d",
               (int)previousSlot, (int)requestedSlot,
               (int)cellular()->getOpenReason());

    if (!startSimInspectionAttempt()) {

        finishSimInspection(NET_MGR_SIM_FAILED);

        return;
    }
}

static void checkSimInspection(void) {

    if (stage != NET_MGR_WAIT_SIM_INSPECTION)
        return;

    Cellular* cel = cellular();

    CellOpenStatus_t status = cel->getOpenStatus();

    if (status == CELL_OPEN_PENDING)
        return;

    if (status != CELL_OPEN_SUCCESS) {

        handleUnknownSimInspection();

        return;
    }

    SimCardSlot activeSlot;

    if (cel->refreshActiveSlot(&activeSlot) != CELL_ERR_OK ||
        activeSlot != requestedSlot) {

        handleUnknownSimInspection();

        return;
    }

    SimStatus_t simStatus = OOP_CALL(cel, getSimStatus, activeSlot);

    cel->refreshImei();

    if (simStatus != SIM_STATUS_OK) {

        cel->cacheSimInspection(requestedSlot, false);

        handleUnknownSimInspection();

        return;
    }

    cel->refreshSimInfo();

    cel->cacheSimInspection(activeSlot, true);

    LOG_NETMGR("NetworkMgr: SIM inspection successful, slot=%d",
               (int)activeSlot);

    finishSimInspection(NET_MGR_SIM_DETECTED);
}

static NetMgrSimResult_t inspectSimInternal(SimCardSlot         slot,
                                            NetMgrSimDoneCb     cb,
                                            bool                allowFallback,
                                            NetMgrSimProgressCb progressCb) {

    if (!sys()->module.gprs)
        return NET_MGR_SIM_FAILED;

    if (slot != SIM_SLOT_1 && slot != SIM_SLOT_2)
        return NET_MGR_SIM_FAILED;

    if (slot == SIM_SLOT_2 && DEV_SIM_SLOT_NUM < 2)
        return NET_MGR_SIM_FAILED;

    Cellular* cel = cellular();

    if (isBusy() || network()->isInitializing() || cel->isBusy()) {

        return NET_MGR_SIM_BUSY;
    }

    if (cel->getOpenStatus() == CELL_OPEN_SUCCESS)
        return NET_MGR_SIM_BUSY;

    if (sys()->module.wifi) {

        WifiAutoConnector* ac = wifiAutoConnector();

        if (ac->isReady() && !ac->canHandoff())
            return NET_MGR_SIM_BUSY;
    }

    requestedSlot     = slot;
    simInspectionAuto = allowFallback;
    simProgressCb     = progressCb;

    simInspectionFallbackAllowed = allowFallback && DEV_SIM_SLOT_NUM >= 2;

    stage = NET_MGR_WAIT_SIM_INSPECTION;

    if (!startSimInspectionAttempt()) {

        if (cel->closeModule() != CELL_ERR_OK)
            LOG_ERROR("NetworkMgr: inspection cleanup failed");

        simInspectionFallbackAllowed = false;
        stage                        = NET_MGR_IDLE;

        return NET_MGR_SIM_FAILED;
    }

    simDoneCb = cb;

    getEventloop()->registerChecker(checkSimInspection);

    return NET_MGR_SIM_PENDING;
}

static void startWifiChecker(void) {

    wifiOperationTick = GET_TICK();

    if (wifiCheckerRegistered)
        return;

    wifiCheckerRegistered = true;

    getEventloop()->registerChecker(checkWifiTimeout);
}

static void stopWifiChecker(void) {

    if (!wifiCheckerRegistered)
        return;

    wifiCheckerRegistered = false;

    getEventloop()->unregisterChecker(checkWifiTimeout);
}

static void checkWifiTimeout(void) {

    uint32_t timeout;

    switch (stage) {

    case NET_MGR_WAIT_WIFI_DISCONNECT:
        timeout = WIFI_DISCONNECT_TIMEOUT_MS;
        break;

    case NET_MGR_WAIT_WIFI_CONNECT:
        timeout = WIFI_CONNECT_TIMEOUT_MS;
        break;

    case NET_MGR_DRAIN_WIFI_DISCONNECT:
    case NET_MGR_DRAIN_WIFI_CONNECT:
        timeout = WIFI_DRAIN_TIMEOUT_MS;
        break;

    case NET_MGR_RECOVER_WIFI:
        timeout = 0U;
        break;

    case NET_MGR_WAIT_WIFI_SCAN:
        timeout = WIFI_SCAN_TIMEOUT_MS;
        break;

    case NET_MGR_DRAIN_WIFI_SCAN:
        timeout = WIFI_SCAN_DRAIN_TIMEOUT_MS;
        break;

    default:
        stopWifiChecker();
        return;
    }

    if ((uint32_t)(GET_TICK() - wifiOperationTick) < timeout)
        return;

    switch (stage) {

    case NET_MGR_WAIT_WIFI_DISCONNECT:
    case NET_MGR_WAIT_WIFI_CONNECT: {

        LOG_ERROR("NetworkMgr: WiFi operation timeout, stage=%d", (int)stage);

        stage = stage == NET_MGR_WAIT_WIFI_DISCONNECT
                    ? NET_MGR_DRAIN_WIFI_DISCONNECT
                    : NET_MGR_DRAIN_WIFI_CONNECT;

        wifiOperationTick = GET_TICK();

        NetMgrWifiDoneCb cb = wifiDoneCb;

        wifiDoneCb = NULL;

        if (cb != NULL)
            cb(NET_MGR_CONN_TIMEOUT);

        break;
    }

    case NET_MGR_DRAIN_WIFI_DISCONNECT:
    case NET_MGR_DRAIN_WIFI_CONNECT:

        LOG_WARN("NetworkMgr: WiFi drain timeout");

        stage = NET_MGR_RECOVER_WIFI;

        break;

    case NET_MGR_RECOVER_WIFI: {

        LOG_WARN("NetworkMgr: recovering WiFi HAL");

        WifiErr_t err = wifi()->recoverModule();

        if (err != WIFI_ERR_OK) {

            LOG_ERROR("NetworkMgr: WiFi recovery failed=%d", (int)err);

            stage = NET_MGR_WIFI_RECOVERY_FAILED;

            stopWifiChecker();

            return;
        }

        LOG_NETMGR("NetworkMgr: WiFi recovery successful");

        finishConnection(NET_MGR_CONN_TIMEOUT);

        break;
    }

    case NET_MGR_WAIT_WIFI_SCAN:

        LOG_ERROR("NetworkMgr: WiFi scan timeout");

        stage             = NET_MGR_DRAIN_WIFI_SCAN;
        wifiOperationTick = GET_TICK();

        break;

    case NET_MGR_DRAIN_WIFI_SCAN:

        LOG_WARN("NetworkMgr: WiFi scan drain timeout");

        stage = NET_MGR_RECOVER_WIFI;

        break;

    default:
        break;
    }
}

static NetMgrSimResult_t inspectSim(SimCardSlot slot, NetMgrSimDoneCb cb) {

    return inspectSimInternal(slot, cb, false, NULL);
}

static NetMgrSimResult_t inspectSimAuto(NetMgrSimDoneCb     cb,
                                        NetMgrSimProgressCb progressCb) {

    SimCardSlot slot = (SimCardSlot)settings()->terminal.preferredSimSlot;

    if (slot != SIM_SLOT_1 && slot != SIM_SLOT_2)
        slot = SIM_SLOT_1;

    if (slot == SIM_SLOT_2 && DEV_SIM_SLOT_NUM < 2)
        slot = SIM_SLOT_1;

    return inspectSimInternal(slot, cb, true, progressCb);
}

/*********************************************************/

OOP_CTOR(NetworkMgr) {

    /* WiFi */
    self->startWifiScan   = startWifiScan;
    self->connectWifi     = connectWifi;
    self->handleWifiEvent = handleWifiEvent;

    /* Cellular */
    self->connectCellular     = connectCellular;
    self->connectCellularAuto = connectCellularAuto;
    self->handleCellEvent     = handleCellEvent;

    self->maintainCellular = maintainCellular;

    /* Common */
    self->isBusy = isBusy;

    self->checkReadiness = checkReadiness;

    self->inspectSim     = inspectSim;
    self->inspectSimAuto = inspectSimAuto;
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