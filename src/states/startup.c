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
#include "pinMgr/pinMgr.h"
#include "printer/printer.h"

static lv_obj_t* startUpPage;
static lv_obj_t* label;

static void finishStartup(void);

static void onSimProgress(SimCardSlot slot) {

    Phrases_t phrase =
        slot == SIM_SLOT_1 ? PHRASE_CHECKING_SIM_1 : PHRASE_CHECKING_SIM_2;

    SHOW_INFO(INFO_WAITING, phraseGetDef(phrase),
              phraseGetDef(PHRASE_PLEASE_WAIT));
}
static void onStartupCellularDone(NetMgrConnResult_t result,
                                  const CellSimInfo* simInfo) {

    if (result == NET_MGR_CONN_SUCCESS) {

        statusBar()->setCellularOperator(simInfo != NULL ? simInfo->imsi
                                                         : NULL);

        LOG_CELL("Startup: cellular connected");

    } else {

        statusBar()->setCellularOperator(NULL);

        LOG_ERROR("Startup: cellular connection failed");
    }

    finishStartup();
}

static bool startStartupCellular(void) {

    if (!sys()->module.gprs)
        return false;

    if (settings()->terminal.netRoute != NET_ROUTE_CELLULAR)
        return false;

    SimCardSlot slot = (SimCardSlot)settings()->terminal.preferredSimSlot;

    if (slot != SIM_SLOT_1 && slot != SIM_SLOT_2) {

        LOG_WARN("Startup: invalid preferred SIM");

        return false;
    }

    if (slot == SIM_SLOT_2 && DEV_SIM_SLOT_NUM < 2)
        return false;

    statusBar()->setCellularOperator(NULL);

    LOG_CELL("Startup: connecting cellular, slot=%d", (int)slot);

    NetMgrConnResult_t result =
        networkMgr()->connectCellularAuto(onStartupCellularDone, onSimProgress);

    if (result != NET_MGR_CONN_PENDING) {

        LOG_ERROR("Startup: cellular request rejected=%d", (int)result);
        return false;
    }
    return true;
}

static void initWifiPwdMgr(void) {
    WifiPwdMgr* mgr = wifiPwdMgr();

    if (mgr->isReady()) {
        LOG_NETMGR("WifiPwdMgr already initialized");
        return;
    }

    WifiPmResult result = mgr->init(WIFI_PM_STORAGE_SLOTS);

    if (result != WIFI_PM_OK) {
        LOG_ERROR("WifiPwdMgr initialization failed: %d", (int)result);
        return;
    }

    LOG_NETMGR("WifiPwdMgr initialized successfully");
    LOG_NETMGR("WifiPwdMgr stored networks: %u", (unsigned)mgr->count());
}

static bool initWifiAutoConnector(void) {
    WifiAutoConnector* mgr = wifiAutoConnector();

    /* Prevent repeated initialization. */
    if (mgr->isReady()) {
        LOG_NETMGR("WifiAutoConnector already initialized");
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

    LOG_NETMGR("WifiAutoConnector initialized successfully");
    LOG_NETMGR("WifiAutoConnector stage=%d", (int)mgr->getStage());

    return true;
}

static void beepOnceIfNotMuted() {
    if (settings()->terminal.devVolume) {
        OOP_CALL(sys(), beepOnce);
    }
}

static void finishStartup(void) {

    NetRoute_t route = settings()->terminal.netRoute;

    if (route == NET_ROUTE_WIFI && sys()->module.wifi) {

        LOG_NETMGR("Startup: initializing WiFi route");

        Result_t res = network()->startInit(route);

        if (res.err != ERR_DSC_OK ||
            network()->getInitStatus() != NET_INIT_SUCCESS) {

            LOG_ERROR("Startup: WiFi initialization failed, err=%d",
                      (int)res.err);

        } else {

            LOG_NETMGR("Startup: WiFi initialized");
        }
    }

    LOG_NETMGR("Startup: preferred route=%d, actual route=%d",
               (int)settings()->terminal.netRoute,
               (int)OOP_CALL(network(), getRoute));

    HIDE_INFO();

    GOTO_IDLE();
}

static void onStartupSimDone(NetMgrSimResult_t result) {

    LOG_CELL("Startup: SIM inspection result=%d", (int)result);

    SimCardSlot slot = (SimCardSlot)settings()->terminal.preferredSimSlot;

    CellSimInspection_t inspection = {0};

    if (cellular()->getSimInspection(slot, &inspection) &&
        inspection.detected && inspection.infoValid) {

        statusBar()->setCellularOperator(inspection.info.imsi);

        LOG_CELL("Startup: SIM information available");

    } else {

        statusBar()->setCellularOperator(NULL);

        LOG_WARN("Startup: SIM information unavailable");
    }

    finishStartup();
}

static bool startStartupSim(void) {

    if (!sys()->module.gprs)
        return false;

    SimCardSlot slot = (SimCardSlot)settings()->terminal.preferredSimSlot;

    NetMgrSimResult_t result =
        networkMgr()->inspectSimAuto(onStartupSimDone, onSimProgress);

    return result == NET_MGR_SIM_PENDING;
}

STATE_DEF_ENTER(Startup) {

    KEYPAD_INIT();
    MAG_INIT();
    WIFI_INIT();
    TOUCH_INIT();

    settings()->load();

    disp()->init();
    nth()->init();

    iso8583();

    shifts()->init();
    txnrecord()->init();

    printer()->init();

    createAllStates();

    Core* core = smCore();

    core->registerCallback(disp()->update);
    core->registerCallback(getEventloop()->runCycle);
    core->registerCallback(getTimerHanlder()->runCycle);
    core->registerCallback(nth()->tick);

    pinMgr()->init();

    initWifiPwdMgr();

    if (!initWifiAutoConnector()) {

        LOG_ERROR("WiFi auto connector is unavailable");
    }

    SHOW_INFO(INFO_WAITING, phraseGetDef(PHRASE_DEV_INIT),
              phraseGetDef(PHRASE_PLEASE_WAIT));
    infoPage()->forceUpdate();

    LOG_TRACE("Free space in flash = %lu", OOP_CALL(file(), getFlashFreeSpace));

    LOG_DEBUG("device volume = %d", settings()->terminal.devVolume);

    OOP_CALL(sys(), setVolume, settings()->terminal.devVolume);

    OOP_CALL(sys(), setBrightness, settings()->terminal.brightness);

    statusBar();

    keypad()->setBeepCb(beepOnceIfNotMuted);

    bool pending = false;

    if (settings()->terminal.netRoute == NET_ROUTE_CELLULAR) {

        pending = startStartupCellular();

    } else {

        pending = startStartupSim();
    }

    if (!pending)
        finishStartup();
}

STATE_DEF_EXIT(Startup) {}

STATE_DEF_HANDLE(Startup, TimeOutEvent) {}

OOP_CTOR(Startup, State* parent, const char* name) {
    OOP_CALL_CTOR(State, self, parent, name);
    self->base.vtable.enter         = STATE_ENTER(Startup);
    self->base.vtable.exit          = STATE_EXIT(Startup);
    self->base.vtable.handleTimeout = STATE_HANDLE(Startup, TimeOutEvent);
}