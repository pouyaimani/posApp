#include "merchant.h"
#include "states/states.h"
#include "logger.h"
#include "display.h"
#include "eventAll.h"
#include "ui/menu.h"
#include "sys/sys.h"
#include "wifi/wifi.h"
#include "storage/storage.h"
#include "network/network.h"
#include "cellular/cellular.h"
#include "settings/settings.h"
#include "phrases/phrases.h"
#include "ui/infoPage.h"
#include "inputMgr/inputMgr.h"
#include "menuMgr/menuMgr.h"
#include "infoMgr/infoMgr.h"
#include "wifiMgr/wifiPwdMgr.h"
#include "wifiMgr/wifiAutoConnector.h"
#include "statusBar/statusBar.h"

static const SimCardSlot simSlots[] = {SIM_SLOT_1, SIM_SLOT_2};

static const Phrases_t simPhrase[] = {PHRASE_FIRST_SIM, PHRASE_SEC_SIM};

#define SIM_MENU_SLOT_COUNT (sizeof(simSlots) / sizeof(simSlots[0]))

static Cellular* cel;
static Network*  net;
static SubState* wifiScan;
static SubState* wifiConnect;
static SubState* wifiEnterPass;

static SubState* connections;

static SubState* cellularLogin;

WifiApInfo_t* selectedAp;

static Menu* menu;

static bool manualWifiWaiting = false;

#define WIFI_DISCONNECT_STATE    0
#define WIFI_CONNECT_STATE       1
#define WIFI_AFTER_CONNECT_STATE 2

int connectState = WIFI_DISCONNECT_STATE;

/******************** Wifi connect sub state **********************/

STATE_DEF_ENTER(WifiConnect) {
    SHOW_INFO(INFO_WAITING, phraseGetDef(PHRASE_CONNECTING_2_WIFI),
              phraseGetDef(PHRASE_PLEASE_WAIT));
    connectState = WIFI_DISCONNECT_STATE;
    wifi()->disconnect();
}

STATE_DEF_EXIT(WifiConnect) {}

static void saveWifiInfo(State* parent, WifiApInfo_t* ap, const char* pwd) {
    snprintf(settings()->terminal.wfiSSID, sizeof(settings()->terminal.wfiSSID),
             "%s", ap->essid);
    snprintf(settings()->terminal.wifiMac, sizeof(settings()->terminal.wifiMac),
             "%s", ap->mac);
    settings()->terminal.wifiEnc = ap->secMode;
    snprintf(settings()->terminal.wifiPwd, sizeof(settings()->terminal.wifiPwd),
             "%s", pwd);
    LOG_TRACE("saveWifiInfo: setting route to %d", NET_ROUTE_WIFI);
    Result_t res = network()->setRoute(NET_ROUTE_WIFI);
    if (res.err != ERR_DSC_OK) {
        LOG_TRACE("Unable to set device route.");
        infoMgrsetCommon(parent, parent);
        infoMgr()->run(INFO_ERROR, &infoFinishCtx,
                       phraseGetDef(PHRASE_CONNECTION_ERR), "");
        return;
    }
    // settings()->terminal.netRoute = NET_ROUTE_WIFI;
    settings()->save();
}

/**
 * @brief Remember a successfully connected Wi-Fi network.
 *
 * Must only be called after WIFI_CONNECT_SUCCEED.
 * Credentials are copied into WifiPwdMgr and persisted.
 */
static void saveConnectedWifi(const WifiApInfo_t* ap, const char* pwd) {
    WifiPmAccessPoint pmAp = {0};
    WifiPmResult      result;

    if (ap == NULL || pwd == NULL) {
        LOG_ERROR("saveConnectedWifi: invalid arguments");
        return;
    }

    if (!wifiPwdMgr()->isReady()) {
        LOG_ERROR("saveConnectedWifi: WifiPwdMgr not ready");
        return;
    }

    pmAp.ssid     = ap->essid;
    pmAp.bssid    = ap->mac;
    pmAp.security = ap->secMode;

    result = wifiPwdMgr()->rememberSuccess(&pmAp, pwd);

    if (result != WIFI_PM_OK) {
        LOG_ERROR("saveConnectedWifi: save failed, err=%d", (int)result);
        return;
    }

    LOG_TRACE("saveConnectedWifi: network saved successfully");
    LOG_TRACE("saveConnectedWifi: stored networks=%u",
              (unsigned)wifiPwdMgr()->count());
}

STATE_DEF_HANDLE(WifiConnect, WifiEvent) {
    if (connectState == WIFI_DISCONNECT_STATE) {

        /* Wait for confirmed disconnection. */
        if (ev->type != WIFI_EV_DISCONNECT)
            return;

        LOG_TRACE("WifiConnect: disconnected, starting connection");

        connectState = WIFI_CONNECT_STATE;

        WifiErr_t err = wifi()->connect(selectedAp, inmgr()->input);

        if (err != WIFI_ERR_OK) {
            LOG_ERROR("WifiConnect: connect request failed=%d", (int)err);

            infoMgrsetCommon(state->parent, state->parent);
            infoMgr()->run(INFO_ERROR, &infoFinishCtx,
                           phraseGetDef(PHRASE_CONNECTION_ERR), "");
        }

        return;
    }

    /* Only process connection-result events. */
    if (ev->type != WIFI_EV_CONNECT || connectState != WIFI_CONNECT_STATE)
        return;

    LOG_TRACE("WifiConnect: connect status=%d", (int)ev->connectStatus);

    if (ev->connectStatus == WIFI_CONNECT_SUCCEED) {

        LOG_TRACE("WifiConnect: connected successfully");

        /*
         * NEW: Remember successful Wi-Fi credentials.
         *
         * Save before displaying the result because
         * infoMgr may change states or input ownership.
         */
        saveConnectedWifi(selectedAp, inmgr()->input);

        /* Existing application settings behavior. */
        infoMgrsetCommon(state->parent, state->parent);
        infoMgr()->run(INFO_SUCCESS, &infoFinishCtx,
                       phraseGetDef(PHRASE_CONNECTION_SUCCEED), "");

        saveWifiInfo(state->parent, selectedAp, inmgr()->input);

    } else if (ev->connectStatus == WIFI_CONNECT_FAILED) {

        LOG_ERROR("WifiConnect: connection failed");

        infoMgrsetCommon(state->parent, state->parent);
        infoMgr()->run(INFO_ERROR, &infoFinishCtx,
                       phraseGetDef(PHRASE_CONNECTION_ERR), "");
    }
}

static void WifiConnect(State* parent) {
    wifiConnect = (SubState*)MEM_ALLOC(sizeof(SubState));
    OOP_CALL_CTOR(State, wifiConnect, parent, "wifi connect");
    wifiConnect->vtable.enter      = STATE_ENTER(WifiConnect);
    wifiConnect->vtable.exit       = STATE_EXIT(WifiConnect);
    wifiConnect->vtable.handleWifi = STATE_HANDLE(WifiConnect, WifiEvent);
}

/******************** Wifi Enter pass sub state **********************/

static bool loadSavedWifiPassword(const WifiApInfo_t* ap, char* password,
                                  size_t capacity) {
    WifiPmAccessPoint pmAp = {0};

    if (ap == NULL || password == NULL || capacity == 0u)
        return false;

    /* Keep empty on lookup failure. */
    password[0] = '\0';

    if (!wifiPwdMgr()->isReady())
        return false;

    pmAp.ssid     = ap->essid;
    pmAp.bssid    = ap->mac;
    pmAp.security = ap->secMode;

    WifiPmResult result = wifiPwdMgr()->lookup(&pmAp, password, capacity);

    if (result == WIFI_PM_OK) {
        LOG_TRACE("WiFi: saved password found");
        return true;
    }

    LOG_TRACE("WiFi: no saved password, result=%d", (int)result);

    return false;
}

STATE_DEF_ENTER(WifiEnterPass) {
    memset(&inFinishCtx, 0, sizeof(InputFinishCtx));

    inFinishCtx.onFinish = wifiConnect;
    inFinishCtx.onCancel = state->parent;

    if (selectedAp == NULL)
        return;

    /* Initialize password input screen. */
    bool started = inmgr()->run(
        &(InputCfg){
            .type           = INPUT_TYPE_KEYPAD,
            .mode           = INMD_ENTER_ALPHAB,
            .title          = phraseGetDef(PHRASE_WIFI_PIN),
            .info           = selectedAp->essid,
            .maxLen         = 32,
            .timeout        = BACK_IDLE_TMO,
            .tocb           = back2idle,
            .statusBarTitle = phraseGetDef(PHRASE_INP_PIN),
            .maskAlphaB     = true,
        },
        inputComplete, &inFinishCtx);

    if (!started)
        return;

    /* Look up previously saved credentials. */
    if (!wifiPwdMgr()->isReady())
        return;

    WifiPmAccessPoint ap = {.ssid     = selectedAp->essid,
                            .bssid    = selectedAp->mac,
                            .security = selectedAp->secMode};

    char savedPwd[WIFI_PM_PASSWORD_CAPACITY] = {0};

    WifiPmResult result = wifiPwdMgr()->lookup(&ap, savedPwd, sizeof(savedPwd));

    if (result == WIFI_PM_OK) {

        /*
         * Current input configuration supports 32 characters.
         * Do not silently truncate longer saved passwords.
         */
        if (strlen(savedPwd) <= 32u) {

            inmgr()->set(INPUT_TYPE_KEYPAD, savedPwd);

            LOG_TRACE("WiFi: saved password loaded into input");

        } else {
            LOG_WARN("WiFi: saved password exceeds input limit");
        }

    } else if (result == WIFI_PM_ERR_NOT_FOUND) {

        LOG_TRACE("WiFi: no saved password for selected AP");

    } else {

        LOG_ERROR("WiFi: password lookup failed, err=%d", (int)result);
    }

    /* Remove the temporary plaintext copy from the stack. */
    wifiPmSecureZero(savedPwd, sizeof(savedPwd));
}

STATE_DEF_EXIT(WifiEnterPass) {}

static void WifiEnterPass(State* parent) {
    wifiEnterPass = (SubState*)MEM_ALLOC(sizeof(SubState));
    OOP_CALL_CTOR(State, wifiEnterPass, parent, "wifi enter pass");
    wifiEnterPass->vtable.enter = STATE_ENTER(WifiEnterPass);
    wifiEnterPass->vtable.exit  = STATE_EXIT(WifiEnterPass);
}

/******************** Wifi scan sub state **********************/

static Menu* wifiMenu = NULL;

static void startManualWifiScan(State* state) {

    LOG_TRACE("Manual WiFi: startManualWifiScan entered");

    Result_t res = network()->startInit(NET_ROUTE_WIFI);

    if (res.err != ERR_DSC_OK ||
        network()->getInitStatus() != NET_INIT_SUCCESS) {

        LOG_ERROR("Manual WiFi: network init failed, err=%d", (int)res.err);

        infoMgrsetCommon(state->parent, state->parent);

        infoMgr()->run(INFO_ERROR, &infoFinishCtx,
                       phraseGetDef(PHRASE_CONNECTION_ERR), "");

        return;
    }

    settings()->terminal.netRoute = NET_ROUTE_WIFI;
    settings()->save();

    SHOW_INFO(INFO_WAITING, phraseGetDef(PHRASE_SEARCHING_4_WIFI),
              phraseGetDef(PHRASE_PLEASE_WAIT));

    WifiScanSt_t scanSt = OOP_CALL(wifi(), hgetScanStatus);

    LOG_TRACE("Manual WiFi: current scan status=%d, AP count=%u", (int)scanSt,
              (unsigned)wifi()->apList.size);

    if (scanSt == WIFI_SCAN_UNDER_PROCESS) {
        LOG_WARN("Manual WiFi: scan already in progress; "
                 "waiting for existing completion event");
        return;
    }

    if (scanSt == WIFI_SCAN_SUCCEED) {
        LOG_TRACE("Manual WiFi: reusing existing scan status");

        WifiEvent* ev = (WifiEvent*)createEvent(SM_EVENT_WIFI);

        if (ev == NULL) {
            LOG_ERROR("Manual WiFi: unable to create scan event");
            return;
        }

        ev->type       = WIFI_EV_SCAN;
        ev->scanStatus = WIFI_SCAN_SUCCEED;

        DISPATCH_EVENT(ev);
        return;
    }

    LOG_TRACE("Manual WiFi: requesting a new scan");

    WifiErr_t err = wifi()->startScan();
    if (err != WIFI_ERR_OK) {
        LOG_ERROR("Manual WiFi: startScan failed, err=%d", (int)err);
        infoMgrsetCommon(state->parent, state->parent);
        infoMgr()->run(INFO_ERROR, &infoFinishCtx,
                       phraseGetDef(PHRASE_SEARCHING_WIFI_ERR), "");
        return;
    }

    LOG_TRACE("Manual WiFi: new scan request accepted");
}

STATE_DEF_ENTER(WifiScan) {
    WifiAutoConnector* ac = wifiAutoConnector();

    manualWifiWaiting = false;

    /*
     * Manual Wi-Fi takes priority.
     * This immediately blocks new automatic cycles in Idle.
     */
    wifi()->onUserSelection = true;

    LOG_TRACE("Manual WiFi: selection requested");

    if (ac->isReady() && !ac->canHandoff()) {

        manualWifiWaiting = true;

        LOG_TRACE("Manual WiFi: waiting for auto, stage=%d",
                  (int)ac->getStage());

        /*
         * Stop after the current HAL operation completes.
         * Do not cancel the operation directly.
         */
        ac->requestStop();

        SHOW_INFO(INFO_WAITING, phraseGetDef(PHRASE_PLEASE_WAIT), "");

        return;
    }

    LOG_TRACE("Manual WiFi: HAL available");

    startManualWifiScan(state);
}

STATE_DEF_EXIT(WifiScan) {
    if (wifiMenu) {
        ui_menu_destroy(wifiMenu);
        MEM_FREE(wifiMenu);
        wifiMenu = NULL;
    }
}

STATE_DEF_HANDLE(WifiScan, KeypadEvent) {
    if (wifiMenu) {
        ui_menu_handleItem(wifiMenu, ev->key);
        if (ev->key == KEY_ESC) {
            ui_menu_hide(wifiMenu);
            SM_GOTO(state->parent);
        } else if (ev->key == KEY_ENTER) {
            ui_menu_hide(wifiMenu);
            SM_GOTO(wifiEnterPass);
            selectedAp = &wifi()->apList.list[wifiMenu->idx];
        } else if (ev->key > KEY_0 && ev->key <= KEY_9) {
            if (((int)ev->key) <= wifi()->apList.size) {
                selectedAp = &wifi()->apList.list[((int)ev->key) - 1];
                ui_menu_hide(wifiMenu);
                SM_GOTO(wifiEnterPass);
            }
        }
    }
}

STATE_DEF_HANDLE(WifiScan, WifiEvent) {
    LOG_TRACE("Manual WiFi: event type=%d, waiting=%d, AP count=%u",
              (int)ev->type, (int)manualWifiWaiting,
              (unsigned)wifi()->apList.size);

    if (ev->type == WIFI_EV_SCAN) {
        LOG_TRACE("Manual WiFi: scan event status=%d", (int)ev->scanStatus);
    }

    if (manualWifiWaiting) {
        WifiAutoConnector* ac = wifiAutoConnector();

        if (!ac->canHandoff()) {
            LOG_TRACE("Manual WiFi: still waiting, auto stage=%d",
                      (int)ac->getStage());
            return;
        }

        manualWifiWaiting = false;
        LOG_TRACE("Manual WiFi: auto operation completed, event type=%d",
                  (int)ev->type);

        if (ev->type == WIFI_EV_SCAN) {
            /*
             * The automatic scan completed while manual selection waited.
             * Its AP list is already in wifi()->apList.
             * Let the scan-result handler below inspect that list.
             */
            LOG_TRACE("Manual WiFi: reusing auto scan, status=%d, AP count=%u",
                      (int)ev->scanStatus, (unsigned)wifi()->apList.size);
        } else {
            /*
             * The automatic disconnect/connect completed.
             * We still need a scan result to populate the manual menu.
             */
            LOG_TRACE("Manual WiFi: handoff after non-scan event, "
                      "starting manual scan");
            startManualWifiScan(state);
            return;
        }
    }

    if (ev->type != WIFI_EV_SCAN) {
        LOG_TRACE("Manual WiFi: ignoring non-scan event type=%d",
                  (int)ev->type);
        return;
    }

    if (ev->scanStatus == WIFI_SCAN_SUCCEED) {
        uint16_t count = wifi()->apList.size;

        LOG_TRACE("Manual WiFi: scan succeeded, AP count=%u", (unsigned)count);

        if (count == 0u) {
            LOG_WARN("Manual WiFi: scan succeeded but AP list is empty");
            infoMgrsetCommon(state->parent, state->parent);
            infoMgr()->run(INFO_ERROR, &infoFinishCtx,
                           phraseGetDef(PHRASE_SEARCHING_WIFI_ERR), "");
            return;
        }

        if (wifiMenu != NULL) {
            LOG_WARN("Manual WiFi: AP menu already exists, ignoring scan");
            return;
        }

        wifiMenu = MEM_ALLOC(sizeof(*wifiMenu));
        if (wifiMenu == NULL) {
            LOG_ERROR("Manual WiFi: AP menu allocation failed");
            infoMgrsetCommon(state->parent, state->parent);
            infoMgr()->run(INFO_ERROR, &infoFinishCtx,
                           phraseGetDef(PHRASE_SEARCHING_WIFI_ERR), "");
            return;
        }

        ui_menu_create(wifiMenu, disp()->screen, phraseGetDef(PHRASE_WIFI));

        for (uint16_t i = 0; i < count; i++) {
            DEFINE_STRING(safeSsid, 64);
            normalizeSsid(wifi()->apList.list[i].essid,
                          sizeof(wifi()->apList.list[i].essid), safeSsid,
                          sizeof(safeSsid));
            LOG_TRACE("Manual WiFi: adding AP menu item index=%u", (unsigned)i);
            ui_menu_addItem(wifiMenu, safeSsid, LV_TEXT_ALIGN_RIGHT,
                            wifiEnterPass, NULL, NULL);
        }

        LOG_TRACE("Manual WiFi: displaying AP menu, count=%u", (unsigned)count);

        HIDE_INFO();
        ui_menu_show(wifiMenu);
    } else if (ev->scanStatus == WIFI_SCAN_FAILED) {
        LOG_ERROR("Manual WiFi: scan failed");
        infoMgrsetCommon(state->parent, state->parent);
        infoMgr()->run(INFO_ERROR, &infoFinishCtx,
                       phraseGetDef(PHRASE_SEARCHING_WIFI_ERR), "");
    } else {
        LOG_TRACE("Manual WiFi: scan event is not terminal, status=%d",
                  (int)ev->scanStatus);
    }
}

STATE_DEF_HANDLE(WifiScan, TimeOutEvent) {
    if (manualWifiWaiting) {
        LOG_ERROR("Manual WiFi: timeout waiting for HAL, auto stage=%d",
                  (int)wifiAutoConnector()->getStage());

        manualWifiWaiting = false;

        /*
         * Abandon this manual request.
         * Do not start another scan until HAL recovery.
         */
        wifi()->onUserSelection = false;
    }
    infoMgrsetCommon(state->parent, state->parent);
    infoMgr()->run(INFO_ERROR, &infoFinishCtx,
                   phraseGetDef(PHRASE_SEARCHING_WIFI_ERR), "");
}

static void WifiScan(State* parent) {
    wifiScan = (SubState*)MEM_ALLOC(sizeof(SubState));
    OOP_CALL_CTOR(State, wifiScan, parent, "wifi Scan");
    wifiScan->vtable.enter         = STATE_ENTER(WifiScan);
    wifiScan->vtable.exit          = STATE_EXIT(WifiScan);
    wifiScan->vtable.handleWifi    = STATE_HANDLE(WifiScan, WifiEvent);
    wifiScan->vtable.handleKeypad  = STATE_HANDLE(WifiScan, KeypadEvent);
    wifiScan->vtable.handleTimeout = STATE_HANDLE(WifiScan, TimeOutEvent);

    OOP_CALL(wifiScan, setTimeOut, SECS(30));
}

/******************** Cellular connect sub state **********************/

static void showCellularError(const char* detail) {
    infoMgrsetCommon(connections, connections);

    infoMgr()->run(INFO_ERROR, &infoFinishCtx,
                   phraseGetDef(PHRASE_CONNECTION_ERR),
                   detail != NULL ? detail : "");
}

static void onSelectingSim(uint16_t idx, void* userData) {
    VAR_UNUSED(userData);

    if (idx >= SIM_MENU_SLOT_COUNT || idx >= DEV_SIM_SLOT_NUM) {
        LOG_ERROR("Cellular: invalid SIM menu index=%u", (unsigned)idx);
        return;
    }

    SimCardSlot slot = simSlots[idx];

    LOG_TRACE("Cellular: SIM selection requested, slot=%d", (int)slot);

    if (OOP_CALL(network(), getRoute) != NET_ROUTE_CELLULAR) {

        Result_t res = network()->setRoute(NET_ROUTE_CELLULAR);

        if (res.err != ERR_DSC_OK) {

            LOG_ERROR("Cellular: setRoute failed, err=%d", (int)res.err);

            showCellularError(NULL);
            return;
        }

    } else {

        LOG_CELL("Cellular: route already configured");
    }

    /*
     * Configured route is independent of
     * the actual cellular connection.
     */
    settings()->terminal.netRoute = NET_ROUTE_CELLULAR;
    settings()->save();

    /* Select SIM slot. */
    CellErr_t err = cel->selectSim(slot);

    switch (err) {

    case CELL_ERR_OK:
    case CELL_ERR_PENDING:

        SM_GOTO(cellularLogin);
        break;

    default:

        showCellularError(phraseGetDef(PHRASE_CHECK_SIM_STAT));

        break;
    }

    /* Verify that the requested slot is actually active. */
    SimCardSlot activeSlot;

    err = cellular()->getActiveSlot(&activeSlot);

    if (err != CELL_ERR_OK || activeSlot != slot) {
        LOG_ERROR("Cellular: unable to verify selected SIM");

        showCellularError(phraseGetDef(PHRASE_CHECK_SIM_STAT));
        return;
    }

    /* Query SIM status directly using the new HAL interface. */
    SimStatus_t simStatus = OOP_CALL(cel, getSimStatus, slot);

    if (simStatus != SIM_STATUS_OK) {
        LOG_ERROR("Cellular: SIM validation failed, "
                  "slot=%d, status=%d",
                  (int)slot, (int)simStatus);

        showCellularError(phraseGetDef(PHRASE_CHECK_SIM_STAT));
        return;
    }

    LOG_TRACE("Cellular: SIM validated, starting PPP");

    SM_GOTO(cellularLogin);
}

/******************** Cellular login substate ********************/

STATE_DEF_ENTER(CellularLogin) {

    LOG_TRACE("CellularLogin: entering");

    SHOW_INFO(INFO_WAITING, phraseGetDef(PHRASE_CONNECTIING_2_NET),
              phraseGetDef(PHRASE_PLEASE_WAIT));

    CellErr_t err = cel->startPPPlogin(NULL, NULL, NULL, NULL);

    if (err != CELL_ERR_OK) {

        LOG_ERROR("CellularLogin: PPP request failed, err=%d", (int)err);

        showCellularError(NULL);
        return;
    }

    LOG_TRACE("CellularLogin: PPP request accepted");
}

STATE_DEF_EXIT(CellularLogin) { LOG_TRACE("CellularLogin: exiting"); }

STATE_DEF_HANDLE(CellularLogin, CellEvent) {

    LOG_CELL("CellularLogin: PPP event, status=%d", (int)ev->pppSt);

    switch (ev->pppSt) {

    case CELL_PPP_SUCCESS:

        LOG_CELL("CellularLogin: connected successfully");

        infoMgrsetCommon(state->parent, state->parent);

        infoMgr()->run(INFO_SUCCESS, &infoFinishCtx,
                       phraseGetDef(PHRASE_CONNECTION_SUCCEED), "");

        CellSimInfo simInfo = {0};

        if (OOP_CALL(cellular(), getSimInfo, &simInfo) == CELL_ERR_OK) {

            statusBar()->setCellularOperator(simInfo.imsi);

        } else {
            statusBar()->setCellularOperator(NULL);
        }

        break;

    case CELL_PPP_TIMEOUT:

        LOG_ERROR("CellularLogin: connection timed out");

        showCellularError(NULL);

        break;

    case CELL_PPP_FAILURE:
    case CELL_PPP_INVALID:

        LOG_ERROR("CellularLogin: connection failed");

        showCellularError(NULL);

        break;

    default:
        break;
    }
}

STATE_DEF_HANDLE(CellularLogin, KeypadEvent) {
    /* Ignore keypad input during PPP login. */
}

static void CellularLogin(State* parent) {

    cellularLogin = MEM_ALLOC(sizeof(SubState));

    OOP_CALL_CTOR(State, cellularLogin, parent, "cellular login");

    cellularLogin->vtable.enter = STATE_ENTER(CellularLogin);

    cellularLogin->vtable.exit = STATE_EXIT(CellularLogin);

    cellularLogin->vtable.handleKeypad =
        STATE_HANDLE(CellularLogin, KeypadEvent);

    cellularLogin->vtable.handleCell = STATE_HANDLE(CellularLogin, CellEvent);
}

static void showSimSlotMenu(uint16_t idx, void* userData) {
    VAR_UNUSED(idx);
    VAR_UNUSED(userData);

    LOG_TRACE("Connections: opening SIM selection menu");

    // Result_t res = network()->init(NET_ROUTE_CELLULAR);

    // if (res.err != ERR_DSC_OK) {

    //     LOG_ERROR("Cellular: initialization failed, err=%d", (int)res.err);

    //     showCellularError(NULL);
    //     return;
    // }

    Menu* simMenu = MEM_ALLOC(sizeof(*simMenu));

    if (simMenu == NULL) {
        LOG_ERROR("Cellular: SIM menu allocation failed");
        showCellularError(NULL);
        return;
    }

    if (ui_menu_create(simMenu, disp()->screen,
                       phraseGetDef(PHRASE_CONNECTION)) != ERR_OK) {

        MEM_FREE(simMenu);
        showCellularError(NULL);
        return;
    }

    SimCardSlot activeSlot;

    bool hasActiveSlot = cel->getActiveSlot(&activeSlot) == CELL_ERR_OK;

    int checkedIdx = -1;

    for (size_t i = 0; i < DEV_SIM_SLOT_NUM && i < SIM_MENU_SLOT_COUNT; i++) {

        int rowIdx = simMenu->cnt;

        ui_menu_addItem(simMenu, phraseGetDef(simPhrase[i]),
                        LV_TEXT_ALIGN_RIGHT, NULL, onSelectingSim, NULL);

        if (simMenu->cnt == rowIdx) {
            LOG_ERROR("Cellular: unable to add SIM menu item");

            ui_menu_destroy(simMenu);
            MEM_FREE(simMenu);
            showCellularError(NULL);
            return;
        }

        if (hasActiveSlot && activeSlot == simSlots[i]) {
            checkedIdx = rowIdx;
        }
    }

    if (simMenu->cnt == 0) {
        ui_menu_destroy(simMenu);
        MEM_FREE(simMenu);
        showCellularError(NULL);
        return;
    }

    if (checkedIdx >= 0) {
        ui_menu_set_checked(simMenu, checkedIdx);
    }

    static MenuMgrCfg cfg = {.timeout   = BACK_IDLE_TMO,
                             .onTimeOut = back2idle,
                             .onExit    = NULL,
                             .userData  = NULL,
                             .ownsMenu  = true};

    menuMgr()->run(simMenu, connections, &cfg);
}

/******************** Connection sub state **********************/

static bool isNetConnected(NetRoute_t route) {

    switch (route) {

    case NET_ROUTE_CELLULAR:

        return OOP_CALL(cel, getPPPstatus) == CELL_PPP_SUCCESS;

    case NET_ROUTE_WIFI:

        return OOP_CALL(wifi(), getConnectStatus) == WIFI_CONNECT_SUCCEED;

    case NET_ROUTE_ETH:
    default:

        return false;
    }
}

static bool createUi(void) {

    menu = MEM_ALLOC(sizeof(*menu));

    if (menu == NULL) {
        LOG_ERROR("Connections: menu allocation failed");
        return false;
    }

    if (ui_menu_create(menu, disp()->screen, phraseGetDef(PHRASE_CONNECTION)) !=
        ERR_OK) {

        MEM_FREE(menu);
        menu = NULL;

        return false;
    }

    int chosenIdx = -1;

    NetRoute_t route = OOP_CALL(net, getRoute);

    LOG_TRACE("Connections: configured route=%d", (int)route);

    if (sys()->module.wifi) {

        int idx = menu->cnt;

        ui_menu_addItemWithDetail(menu, phraseGetDef(PHRASE_WIFI),
                                  LV_TEXT_ALIGN_RIGHT, wifiScan, NULL, NULL);

        if (route == NET_ROUTE_WIFI && menu->cnt > idx) {
            chosenIdx = idx;
        }
    }

    if (sys()->module.gprs) {

        int idx = menu->cnt;

        ui_menu_addItemWithDetail(menu, phraseGetDef(PHRASE_GPRS),
                                  LV_TEXT_ALIGN_RIGHT, NULL, showSimSlotMenu,
                                  NULL);

        if (route == NET_ROUTE_CELLULAR && menu->cnt > idx) {
            chosenIdx = idx;
        }
    }

    if (menu->cnt == 0) {

        LOG_ERROR("Connections: no available menu items");

        ui_menu_destroy(menu);
        MEM_FREE(menu);
        menu = NULL;

        return false;
    }

    if (chosenIdx >= 0) {

        bool connected = isNetConnected(route);

        Phrases_t phrase = connected ? PHRASE_CONNECTED : PHRASE_NOT_CONNECTED;

        lv_color_t color =
            lv_palette_main(connected ? LV_PALETTE_GREEN : LV_PALETTE_RED);

        ui_menu_set_checked(menu, chosenIdx);

        ui_menu_set_item_detail(menu, chosenIdx, phraseGetDef(phrase), color);

        LOG_TRACE("Connections: selected index=%d, connected=%d", chosenIdx,
                  (int)connected);
    } else {

        LOG_WARN("Connections: configured route is unavailable");
    }

    return true;
}

STATE_DEF_ENTER(Connectios) {

    LOG_TRACE("Connections: entering");

    wifi()->onUserSelection = false;

    if (!createUi()) {

        LOG_ERROR("Connections: unable to create menu");

        SM_GOTO(state->parent);
        return;
    }

    menuMgr()->run(menu, state->parent, &menuCfgBack2idleOBM);

    /* Menu ownership transferred to MenuMgr. */
    menu = NULL;
}

OOP_CTOR(Connections, State* parent, const char* name) {
    OOP_CALL_CTOR(State, self, parent, "connections");
    self->base.vtable.enter = STATE_ENTER(Connectios);

    connections = self;

    WifiScan(self);
    WifiConnect(self);
    WifiEnterPass(self);
    CellularLogin(self);

    cel = cellular();
    net = network();
}