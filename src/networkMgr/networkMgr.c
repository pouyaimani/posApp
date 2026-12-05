#include <string.h>
#include <stdio.h>

#include "networkMgr.h"
#include "network/network.h"
#include "wifi/wifi.h"
#include "settings/settings.h"
#include "logger.h"
#include "wifiMgr/wifiPwdMgr.h"
#include "wifiMgr/wifiAutoConnector.h"

static NetworkMgr* __networkMgr;

typedef enum {
    NET_MGR_IDLE = 0,
    NET_MGR_WAIT_WIFI_DISCONNECT,
    NET_MGR_WAIT_WIFI_CONNECT
} NetMgrStage_t;

static NetMgrStage_t stage = NET_MGR_IDLE;

static WifiApInfo_t requestedAp;

static char requestedPwd[WIFI_PM_PASSWORD_CAPACITY];

/*********************************************************/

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

/*********************************************************/

OOP_CTOR(NetworkMgr) {

    self->startWifiScan   = startWifiScan;
    self->connectWifi     = connectWifi;
    self->handleWifiEvent = handleWifiEvent;
    self->isBusy          = isBusy;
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