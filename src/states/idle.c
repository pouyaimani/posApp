#include "states.h"

#include <stdbool.h>
#include <string.h>
#include "eventloop.h"
#include "magReader/magReader.h"
#include "logger.h"
#include "sys/sys.h"
#include "mylvgl.h"
#include "display.h"
#include "eventAll.h"
#include "wifi/wifi.h"
#include "cellular/cellular.h"
#include "assets.h"
#include "font/myFont.h"
#include "statusBar/statusBar.h"
#include "storage/storage.h"
#include "network/network.h"
#include "timer.h"
#include "states/merchant/merchant.h"
#include "settings/settings.h"
#include "record/txnRecs.h"
#include "record/shiftRecs.h"
#include "utility/utility.h"
#include "receipt/receiptTemplates.h"
#include "phrases/phrases.h"
#include "ui/infoPage.h"
#include "file/file.h"
#include "ui/swipeHint.h"
#include "ui/digitalReceipt.h"
#include "txnMgr.h"
#include "infoMgr/infoMgr.h"
#include "wifiMgr/wifiAutoConnector.h"
#include "ui/splash.h"
#include "pinMgr/pinMgr.h"
#include "reportMgr/reportMgr.h"

static lv_obj_t* mainIcon;

static MerchantFooter merchantFooter;
static UiMenuReveal   menuIcon;

static Timer*    netConnectTimer;
static SwipeHint swipe;

/* Timer callbacks and state transitions must run in the event-loop context. */
static bool idleActive = false;

void showReportResultError(const ReportMgrResult* result, State* prev);

static int8_t printDevInfo() {
    ReceiptData receiptData = {.type = DOC_DEVICE_INFO};
    Receipt     rec;
    Result_t    res = buildReceipt(&rec, &receiptData);
    RETURN_VALUE_IF_NOT(res.err, ERR_DSC_OK, ;, false);
    res = OOP_CALL(&rec, flush);
    LOG_VALUE_IF_NOT(res.err, ERR_DSC_OK, ;);
    OOP_CALL(&rec, destroy);
    return true;
}

void devInfoDone(InfoResult result, void* userData) {
    if (result == INFO_RES_FINISH) {
        printDevInfo();
    }
    SM_GOTO(STATE_IDLE);
}

static void showDevInfo(void* arg) {
    State* state = (State*)arg;
    infoMgrsetCommon(state, state);
    infoFinishCtx.done = devInfoDone;
    infoMgr()->runDevInfo(&infoFinishCtx);
}

static void go2Supporter(void* arg) {
    VAR_UNUSED(arg);
    SM_GOTO(getState(STATE_ID_SUPPORTER));
}

void showKahrobaMenu(void* arg);

int removeFiles(void) {
    OOP_CALL(file(), remove, "/mtd0/tms_stage10_probe_00.bin");
}

int handleMute(void) {
    if (settings()->terminal.devVolume)
        settings()->terminal.devVolume = 0;
    else
        settings()->terminal.devVolume = sys()->maxSound;
    statusBar()->updateVolume();
    settings()->save();
}

static void reprint() {
    SHOW_INFO(INFO_WAITING, phraseGetDef(PHRASE_EXTRACTING_DATA),
              phraseGetDef(PHRASE_PLEASE_WAIT));
    infoPage()->forceUpdate();
    ReportMgrResult result = reportMgrReprintLatest();
    infoPage()->hide();

    if (result.status != REPORT_MGR_OK) {
        showReportResultError(&result, getState(STATE_ID_IDLE));
        return;
    }
    SM_GOTO(getState(STATE_ID_IDLE));
}

static void onPinDone(PinMgrResult result, const char* pin, uint16_t len,
                      void* userData) {
    Key_t* key = (Key_t*)userData;
    switch (result) {
    case PIN_MGR_VALID:
        if (*key == KEY_UP) {
            SM_GOTO(getState(STATE_ID_SETTINGS));
        } else if (*key == KEY_DOWN) {
            reprint();
        }
        break;

    case PIN_MGR_INVALID:
        infoMgrsetCommon(getState(STATE_ID_IDLE), getState(STATE_ID_IDLE));
        infoMgr()->run(INFO_ERROR, &infoFinishCtx,
                       phraseGetDef(PHRASE_INCORRECT_PASSWORD), "");
        break;

    case PIN_MGR_CANCELED:
    case PIN_MGR_TIMEOUT:
    default:
        SM_GOTO(getState(STATE_ID_IDLE));
        break;
    }
}

static bool validatePass(char* pass0, char* pass1, uint8_t len) {
    for (size_t i = 0; i < len; i++) {
        if (pass0[i] != pass1[i]) {
            return false;
        }
    }
    return true;
}

static bool verifyPin(const char* pin, uint16_t len, void* userData) {
    return validatePass(settings()->terminal.merchantPin, pin, len);
}

static void getMerchantPin(Key_t k) {
    static Key_t key;
    key = k;
    pinMgr()->runVerified(&(InputCfg){.type   = INPUT_TYPE_KEYPAD,
                                      .mode   = INMD_ENTER_PIN,
                                      .info   = "",
                                      .title  = phraseGetDef(PHRASE_PASS_ENTRY),
                                      .maxLen = LEN_MAX_PASSWORD,
                                      .minLen = LEN_MAX_PASSWORD,
                                      .timeout = BACK_IDLE_TMO,
                                      .tocb    = back2idle},
                          verifyPin, NULL, onPinDone, &key);
}

static void goToSettings() {
    statusBar()->setInfo(phraseGetDef(PHRASE_SETTINGS));
    OOP_CALL(getState(STATE_ID_SETTINGS), setPrev, getState(STATE_ID_IDLE));
    getMerchantPin(KEY_UP);
}

static void goToLatestPrint() {
    statusBar()->setInfo(phraseGetDef(PHRASE_MENU_REPORTS));
    getMerchantPin(KEY_DOWN);
}

void onPoweroff(int idx, void* userData);

static void poweroff() { onPoweroff(0, NULL); }

static const KeyHandler keyHandler[] = {
    {KEY_0, showKahrobaMenu},
    {KEY_1, NULL},
    {KEY_2, NULL},
    {KEY_3, NULL},
    {KEY_4, handleMute},
    {KEY_5, NULL},
    {KEY_6, NULL},
    {KEY_7, NULL},
    {KEY_8, NULL},
    {KEY_9, NULL},
    {KEY_ENTER, NULL},
    {KEY_CLEAR, showDevInfo},
    {KEY_ESC, NULL},
    {KEY_FUNCTION, go2Supporter},
    {KEY_UP, goToSettings},
    {KEY_DOWN, goToLatestPrint},
    {KEY_POWER_LONG, poweroff},
};

/******************** Automatic network connection ********************/

static void cellAutoConnect(void) {
    return;
    Cellular* cel = cellular();

    /* Requires the generic Cellular::isPPPLoginInProgress() method.
     * Also covers INIT/READY while a previous login is outstanding. */
    if (cel->isPPPLoginInProgress())
        return;

    CellPPPStatus_t status = OOP_CALL(cel, getPPPstatus);

    switch (status) {
    case CELL_PPP_SUCCESS:
    case CELL_PPP_DIALING:
        return;

    case CELL_PPP_INIT:
    case CELL_PPP_READY:
    case CELL_PPP_FAILURE:
        break;

    case CELL_PPP_INVALID:
    default:
        LOG_TRACE("Idle: PPP status unavailable, status=%d", (int)status);
        return;
    }

    SimCardSlot slot;
    CellErr_t   err = cellular()->getActiveSlot(&slot);

    if (err != CELL_ERR_OK) {
        LOG_ERROR("Idle: getActiveSlot failed, err=%d", (int)err);
        return;
    }

    SimStatus_t simStatus = OOP_CALL(cel, getSimStatus, slot);

    if (simStatus != SIM_STATUS_OK) {
        LOG_TRACE("Idle: cellular auto-connect skipped, slot=%d, simStatus=%d",
                  (int)slot, (int)simStatus);
        return;
    }

    LOG_TRACE("Idle: requesting PPP login, slot=%d, status=%d", (int)slot,
              (int)status);

    err = cel->startPPPlogin(NULL, NULL, NULL, NULL);

    if (err != CELL_ERR_OK) {
        LOG_ERROR("Idle: PPP request rejected, err=%d", (int)err);
        return;
    }

    LOG_TRACE("Idle: PPP request accepted");
}

static void netAutoConnect(void* arg) {
    VAR_UNUSED(arg);

    /* Do not start a new operation after leaving Idle. */
    if (!idleActive)
        return;

    NetRoute_t route = OOP_CALL(network(), getRoute);

    switch (route) {
    case NET_ROUTE_WIFI:
        if (sys()->module.wifi && !wifi()->onUserSelection)
            wifiAutoConnect();
        break;

    case NET_ROUTE_CELLULAR:
        // if (sys()->module.gprs)
        //     cellAutoConnect();
        break;

    default:
        break;
    }
}

static void hibernate(void* arg) {
    Idle* idle = (Idle*)arg;
    OOP_CALL(sys(), hibernate);
    OOP_CALL(&idle->base, updateTimers);
}

static void powerOff(void* arg) {
    VAR_UNUSED(arg);
    OOP_CALL(sys(), powerOff);
}

static void setSleepeTimeOutIfChanged(State* idle) {
    static uint32_t sleepTimeout = 0;
    if (settings()->terminal.sleepTimeout != sleepTimeout) {
        sleepTimeout = settings()->terminal.sleepTimeout;
        OOP_CALL(idle, resetTimerTimeOut, hibernate, MINUTES(sleepTimeout));
    }
}

static void setPowerOffTimeOutIfChanged(State* idle) {
    static uint32_t powerOffTimeOut = 0;
    if (settings()->terminal.powerOffTimeOut != powerOffTimeOut) {
        powerOffTimeOut = settings()->terminal.powerOffTimeOut;
        OOP_CALL(idle, resetTimerTimeOut, powerOff, MINUTES(powerOffTimeOut));
    }
}

static void menuEventCb(lv_event_t* e) {
    lv_event_code_t code = lv_event_get_code(e);

    if (code == LV_EVENT_CLICKED) {
        SM_GOTO(getState(STATE_ID_SUPPORTER));
    }
}

static void setTextIfChanged(lv_obj_t* label, const char* txt) {
    if (strcmp(lv_label_get_text(label), txt) == 0) {
        return;
    }

    LV_SET_TEXT(label, txt);
}

STATE_DEF_ENTER(Idle) {
    setSleepeTimeOutIfChanged(state);
    setPowerOffTimeOutIfChanged(state);
    CardHolder* ch  = (CardHolder*)getState(STATE_ID_CARD_HOLDER);
    ch->isMagSwiped = false;
    getEventloop()->registerChecker(magreader()->ioRead);
    LOG_DEBUG("settings()->terminal.isCfgDone  = %d",
              settings()->terminal.isCfgDone);

    setTextIfChanged(merchantFooter.label,
                     settings()->terminal.isCfgDone
                         ? settings()->terminal.merchantName
                         : phraseGetDef(PHRASE_DEV_IS_NOT_CONFIGURED));
    LV_SHOW(menuIcon.container);
    merchantFooterSetVisible(&merchantFooter, true);
    LV_SHOW(mainIcon);
    statusBar()->enDateTimeMode();
    shifts();
    swipeHintShow(&swipe);

    idleActive = true;
    netAutoConnect(NULL);
}

STATE_DEF_EXIT(Idle) {
    idleActive = false;

    getEventloop()->unregisterChecker(magreader()->ioRead);
    LV_HIDE(menuIcon.container);
    merchantFooterSetVisible(&merchantFooter, false);
    LV_HIDE(mainIcon);
    swipeHintHide(&swipe);
}

STATE_DEF_HANDLE(Idle, TimeOutEvent) {}

STATE_DEF_HANDLE(Idle, KeypadEvent) {
    KeyHandler* handler =
        findKeyHandler(keyHandler, ARRAY_COUNT(keyHandler), ev->key);
    if (handler) {
        if (handler->handle)
            handler->handle(state);
    }
}

STATE_DEF_HANDLE(Idle, MagEvent) {
    if (!settings()->terminal.isCfgDone) {
        infoMgrsetCommon(STATE_IDLE, STATE_IDLE);
        infoMgr()->run(INFO_ERROR, &infoFinishCtx,
                       phraseGetDef(PHRASE_DEV_IS_NOT_CONFIGURED), "");
        return;
    }
    CardHolder* ch  = (CardHolder*)getState(STATE_ID_CARD_HOLDER);
    ch->isMagSwiped = true;
    if (settings()->terminal.fixedAmountItem == FIXED_AMNT_DIS) {
        SM_GOTO(getState(STATE_ID_CARD_HOLDER));
    } else {
        SM_GOTO(getState(STATE_ID_FIXED_AMOUNT));
    }
}

static void createUi() {

    mainIcon = lv_img_create(disp()->screen);
    lv_img_set_src(mainIcon, ICON_IDLE_MAIN);
    LV_ALIGN(mainIcon, LV_ALIGN_CENTER, 20, -30);
    LV_SCROLL_DISABLE(mainIcon);
    LV_CLICK_DISABLE(mainIcon);

    lv_obj_set_style_img_recolor(mainIcon, lv_color_hex(UI_COLOR_PRIMARY), 0);
    lv_obj_set_style_img_recolor_opa(mainIcon, LV_OPA_COVER, 0);

    merchantFooterCreate(&merchantFooter, disp()->screen);
    merchantFooterSetName(&merchantFooter,
                          settings()->terminal.isCfgDone
                              ? settings()->terminal.merchantName
                              : phraseGetDef(PHRASE_DEV_IS_NOT_CONFIGURED));

    uiMenuRevealCreate(disp()->screen, &menuIcon, 36, 36);
    LV_CLICKABLE(menuIcon.container);
    LV_ALIGN(menuIcon.container, LV_ALIGN_BOTTOM_RIGHT, -10, -10);
    LV_ADD_EV_CB(menuIcon.container, menuEventCb, LV_EVENT_CLICKED, NULL);
    LV_SCROLL_DISABLE(menuIcon.container);

    /* Play animation once. */
    uiMenuRevealStart(&menuIcon);

    swipeHintCreate(&swipe,
                    disp()->screen, // parent
                    SWIPE_DOWN,     // animation direction
                    7);             // number of arrows

    swipeHintAlign(&swipe, LV_ALIGN_RIGHT_MID, 20, -10);
}

OOP_CTOR(Idle, State* parent, const char* name) {
    OOP_CALL_CTOR(State, self, parent, name);
    self->base.vtable.enter         = STATE_ENTER(Idle);
    self->base.vtable.exit          = STATE_EXIT(Idle);
    self->base.vtable.handleKeypad  = STATE_HANDLE(Idle, KeypadEvent);
    self->base.vtable.handleTimeout = STATE_HANDLE(Idle, TimeOutEvent);
    self->base.vtable.handleMag     = STATE_HANDLE(Idle, MagEvent);

    createUi();

    OOP_CALL(&self->base, enableTimer);
    OOP_CALL(&self->base, addTimer, hibernate,
             MINUTES(settings()->terminal.sleepTimeout), self);
    OOP_CALL(&self->base, addTimer, powerOff,
             MINUTES(settings()->terminal.powerOffTimeOut), self);

    /* The timer remains registered; its callback is gated by idleActive. */
    netConnectTimer = TIMER_CREATE(netAutoConnect, SECS(10), false);
    if (netConnectTimer != NULL) {
        TIMER_START(netConnectTimer);
    } else {
        LOG_ERROR("Idle: unable to create network reconnect timer");
    }
}