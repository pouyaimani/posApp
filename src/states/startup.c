#include "states.h"
#include "logger.h"
#include "eventAll.h"
#include "sys/sys.h"
#include "display.h"
#include "keypad/keypad.h"
#include "touchpad/touchpad.h"
#include "magReader/magReader.h"
#include "eventloop.h"
#include "timer.h"
#include "wifi/wifi.h"
#include "storage/storage.h"
#include "network/network.h"
#include "settings/settings.h"
#include "record/shiftRecs.h"
#include "nth/nth.h"
#include "error.h"
#include "record/txnRecs.h"
#include "file/file.h"
#include "wifiMgr/wifiPwdMgr.h"
#include "wifiMgr/wifiAutoConnector.h"
#include "cellular/cellular.h"
#include "statusBar/statusBar.h"
#include "networkMgr/networkMgr.h"
#include "ui/infoPage.h"
#include "phrases/phrases.h"

static lv_obj_t* startUpPage;
static lv_obj_t* label;

static void onStartupCellularDone(NetMgrConnResult_t result,
                                  const CellSimInfo* simInfo) {
    HIDE_INFO();
    GOTO_IDLE();

    if (result != NET_MGR_CONN_SUCCESS) {

        LOG_ERROR("Startup: cellular connection failed");

        statusBar()->setCellularOperator(NULL);
        statusBar()->enCellularRefresh(false);

        return;
    }

    statusBar()->setCellularOperator(simInfo != NULL ? simInfo->imsi : NULL);

    statusBar()->enCellularRefresh(true);

    LOG_CELL("Startup: cellular connected");
}

static void startStartupCellular(void) {

    if (!sys()->module.gprs)
        return;

    if (settings()->terminal.netRoute != NET_ROUTE_CELLULAR)
        return;

    SimCardSlot slot = (SimCardSlot)settings()->terminal.preferredSimSlot;

    if (slot != SIM_SLOT_1 && slot != SIM_SLOT_2) {

        LOG_WARN("Startup: invalid preferred SIM");

        return;
    }

    if (slot == SIM_SLOT_2 && DEV_SIM_SLOT_NUM < 2)
        return;

    statusBar()->enCellularRefresh(false);
    statusBar()->setCellularOperator(NULL);

    LOG_CELL("Startup: connecting cellular, slot=%d", (int)slot);

    NetMgrConnResult_t result =
        networkMgr()->connectCellular(slot, onStartupCellularDone);

    if (result != NET_MGR_CONN_PENDING) {

        LOG_ERROR("Startup: cellular request rejected=%d", (int)result);
    }
}

static void initWifiPwdMgr(void) {
    WifiPwdMgr* mgr = wifiPwdMgr();

    if (mgr->isReady()) {
        LOG_TRACE("WifiPwdMgr already initialized");
        return;
    }

    WifiPmResult result = mgr->init(WIFI_PM_STORAGE_SLOTS);

    if (result != WIFI_PM_OK) {
        LOG_ERROR("WifiPwdMgr initialization failed: %d", (int)result);
        return;
    }

    LOG_TRACE("WifiPwdMgr initialized successfully");
    LOG_TRACE("WifiPwdMgr stored networks: %u", (unsigned)mgr->count());
}

static bool initWifiAutoConnector(void) {
    WifiAutoConnector* mgr = wifiAutoConnector();

    /* Prevent repeated initialization. */
    if (mgr->isReady()) {
        LOG_TRACE("WifiAutoConnector already initialized");
        return true;
    }

    /* Password manager must be initialized first. */
    if (!wifiPwdMgr()->isReady()) {
        LOG_ERROR("WifiAutoConnector: WifiPwdMgr not ready");
        return false;
    }

    /* Bind the connector to the existing Wi-Fi HAL. */
    WifiAutoPort port;
    wifiAutoPortFill(&port);

    if (!mgr->init(&port)) {
        LOG_ERROR("WifiAutoConnector initialization failed");
        return false;
    }

    LOG_TRACE("WifiAutoConnector initialized successfully");
    LOG_TRACE("WifiAutoConnector stage=%d", (int)mgr->getStage());

    return true;
}

static void beepOnceIfNotMuted() {
    if (settings()->terminal.devVolume) {
        OOP_CALL(sys(), beepOnce);
    }
}

STATE_DEF_ENTER(Startup) {

    KEYPAD_INIT();
    MAG_INIT();
    WIFI_INIT();
    TOUCH_INIT();

    settings()->load();

    disp()->init();
    nth()->init();

    Core* core = smCore();

    core->registerCallback(disp()->update);
    core->registerCallback(getEventloop()->runCycle);
    core->registerCallback(getTimerHanlder()->runCycle);
    core->registerCallback(nth()->tick);

    initWifiPwdMgr();

    if (!initWifiAutoConnector()) {

        LOG_ERROR("WiFi auto connector is unavailable");
    }

    SHOW_INFO(INFO_WAITING, phraseGetDef(PHRASE_DEV_INIT),
              phraseGetDef(PHRASE_PLEASE_WAIT));

    LOG_TRACE("Free space in flash = %lu", OOP_CALL(file(), getFlashFreeSpace));

    shifts()->init();
    txnrecord()->init();

    LOG_DEBUG("device volume = %d", settings()->terminal.devVolume);

    OOP_CALL(sys(), setVolume, settings()->terminal.devVolume);

    OOP_CALL(sys(), setBrightness, settings()->terminal.brightness);

    statusBar();

    if (settings()->terminal.netRoute == NET_ROUTE_CELLULAR) {

        statusBar()->enCellularRefresh(false);
    }

    keypad()->setBeepCb(beepOnceIfNotMuted);

    startStartupCellular();
}

STATE_DEF_EXIT(Startup) {}

STATE_DEF_HANDLE(Startup, TimeOutEvent) {}

OOP_CTOR(Startup, State* parent, const char* name) {
    LOG_TRACE("Constructing Startup ...");
    OOP_CALL_CTOR(State, self, parent, name);
    self->base.vtable.enter         = STATE_ENTER(Startup);
    self->base.vtable.exit          = STATE_EXIT(Startup);
    self->base.vtable.handleTimeout = STATE_HANDLE(Startup, TimeOutEvent);
}