#include "merchant.h"
#include "states/states.h"
#include "logger.h"
#include "display.h"
#include "eventAll.h"
#include "ui/menu.h"
#include "ui/bar.h"
#include "sys/sys.h"
#include "storage/storage.h"
#include "settings/settings.h"
#include "phrases/phrases.h"
#include "ui/infoPage.h"
#include "inputMgr/inputMgr.h"
#include "utility/convert.h"
#include "common.h"
#include "menuMgr/menuMgr.h"
#include "infoMgr/infoMgr.h"
#include "barMgr/barMgr.h"

static char* inputStr;
#define INPUT_SIZE 64

typedef enum {
    SET_ITEM_SOUND = 0,
    SET_ITEM_ENERGY,
    SET_ITEM_RECEIPT,
    SET_ITEM_SCR_LIGHT,
    SET_ITEM_TOUCH,
    SET_ITEM_DATE_TIME,
    SET_ITEM_ALL
} SettingsItem_t;

static State* settingsState;
static State* merchant;
static Menu   uiMenu;

/******************** sound sub state **********************/

static void soundChanged(int32_t value, void* userData) {
    (void)value;
    (void)userData;
    settings()->terminal.devVolume = value;
}

/* Match old EXIT behavior: BOTH Enter and Esc commit the displayed value. */
static void soundComplete(BarResult result, int32_t value, void* userData) {
    State* back = (State*)userData;
    (void)result;

    settings()->save();

    if (back)
        SM_GOTO(back);
}

/* Called by your settings menu's selection handler, not a State.enter. */
static void soundSettings() {
    BarMgr* mgr = barmgr();
    if (!mgr)
        return false;

    BarCfg cfg = {
        .title      = "تنظیم صدا",
        .min        = 0,
        .max        = sys()->maxSound,
        .value      = settings()->terminal.devVolume,
        .timeout    = 0, /* Adjust to project State.setTimeOut semantics. */
        .onChange   = soundChanged,
        .changeData = NULL,
    };

    mgr->run(&cfg, soundComplete, settingsState);
}

/******************** energy sub state **********************/

static void energySettings();

static void energyErrCb(InfoResult res, void* arg) { energySettings(); }

static void getPowerOffTimeOut(void* arg) {
    State*  state = (State*)arg;
    uint8_t val;
    STRING_TO_U8(inmgr()->input, &val);
    if (val <= 0) {
        memset(&infoFinishCtx, 0, sizeof(infoFinishCtx));
        infoFinishCtx.done = energyErrCb;
        infoMgr()->run(INFO_WARNING, &infoFinishCtx,
                       phraseGetDef(PHRASE_INVALID_INPUT), "");
        return;
    }
    settings()->terminal.powerOffTimeOut = val;
    settings()->save();
    infoMgrsetCommon(state, state);
    infoMgr()->run(INFO_SUCCESS, &infoFinishCtx, phraseGetDef(PHRASE_SUC_DONME),
                   "");
}

static void getSleepTime(void* arg) {
    State*  state = (State*)arg;
    uint8_t val;
    STRING_TO_U8(inmgr()->input, &val);
    if (val <= 0) {
        memset(&infoFinishCtx, 0, sizeof(infoFinishCtx));
        infoFinishCtx.done = energyErrCb;
        infoMgr()->run(INFO_WARNING, &infoFinishCtx,
                       phraseGetDef(PHRASE_INVALID_INPUT), "");
        return;
    }
    settings()->terminal.sleepTimeout = val;
    settings()->save();
    infoMgrsetCommon(state, state);
    infoMgr()->run(INFO_SUCCESS, &infoFinishCtx, phraseGetDef(PHRASE_SUC_DONME),
                   "");
}

static void energySettingsCb(int idx, void* userData) {
    if (idx != 0 && idx != 1)
        return;
    Phrases_t  phrase = idx == 0 ? PHRASE_ENTER_SLEEP_TIME_RANGE
                                 : PHRASE_ENTER_POWER_OFF_TIME_RANGE;
    CallBack_t cb     = idx == 0 ? getSleepTime : getPowerOffTimeOut;
    uint8_t    val    = idx == 0 ? settings()->terminal.sleepTimeout
                                 : settings()->terminal.powerOffTimeOut;
    memset(&inFinishCtx, 0, sizeof(InputFinishCtx));
    inFinishCtx.onCancel = settingsState;
    inFinishCtx.cb       = cb;
    inFinishCtx.userData = settingsState;
    inmgr()->run(&(InputCfg){.type    = INPUT_TYPE_KEYPAD,
                             .mode    = INMD_ENTER_NUMBERS,
                             .title   = phraseGetDef(phrase),
                             .info    = phraseGetDef(PHRASE_MINUTE),
                             .maxLen  = 2,
                             .timeout = BACK_IDLE_TMO,
                             .tocb    = back2idle},
                 inputComplete, &inFinishCtx);
    DEFINE_STRING(str, 4);
    U8_TO_STRING(&val, str);
    inmgr()->set(INPUT_TYPE_KEYPAD, str);
}

static void energySettings() {
    ui_menu_create(&uiMenu, disp()->screen, phraseGetDef(PHRASE_ENERGY_SAVING));
    ui_menu_addItem(&uiMenu, phraseGetDef(PHRASE_ENERGI_SAVING_RANGE),
                    LV_TEXT_ALIGN_RIGHT, NULL, energySettingsCb, NULL);
    ui_menu_addItem(&uiMenu, phraseGetDef(PHRASE_OFF_RANGE),
                    LV_TEXT_ALIGN_RIGHT, NULL, energySettingsCb, NULL);
    menuMgr()->run(&uiMenu, settingsState, &menuCfgBack2idleOBC);
}

/******************** receipt sub state **********************/
static const Phrases_t receiptItemTxt[4] = {
    PHRASE_AUTO_PRINT,
    PHRASE_SEC_PRINT_TIME,
    PHRASE_PRINT_MERCHANT_REC,
    PHRASE_PRINT_MODEL,
};

static void receiptSettings();

static void back2printSettings(void* arg) { receiptSettings(); }

static void setAutoPrintRec(void* arg) {
    ui_menu_set_checked(&uiMenu, uiMenu.idx);
    settings()->terminal.autoPrint = !uiMenu.idx;
    settings()->save();
}

static void autoPrint() {
    MenuMgrCfg menuCfg = {
        .timeout   = BACK_IDLE_TMO,
        .onTimeOut = back2idle,
        .onExit    = back2printSettings,
        .userData  = NULL,
        .ownsMenu  = false,
    };

    ui_menu_on_off(&uiMenu, disp()->screen, setAutoPrintRec, NULL,
                   phraseGetDef(PHRASE_AUTO_PRINT));
    ui_menu_set_checked(&uiMenu, !settings()->terminal.autoPrint);
    menuMgr()->run(&uiMenu, NULL, &menuCfg);
}

static void getSecRecPrintTime(InputResult result, void* userData) {
    if (result == INPUT_RES_FINISHED) {
        uint8_t val;
        STRING_TO_U8(inmgr()->input, &val);
        settings()->terminal.secReceiptPrintTime = val;
        settings()->save();
        memset(&infoFinishCtx, 0, sizeof(infoFinishCtx));
        infoFinishCtx.done = back2printSettings;
        infoMgr()->run(INFO_SUCCESS, &infoFinishCtx,
                       phraseGetDef(PHRASE_SUC_DONME), "");
    } else
        back2printSettings(NULL);
}

static void secPrintTime() {
    inmgr()->run(&(InputCfg){.type    = INPUT_TYPE_KEYPAD,
                             .mode    = INMD_ENTER_NUMBERS,
                             .title   = phraseGetDef(PHRASE_SEC_REC_TIME),
                             .info    = phraseGetDef(PHRASE_SECOND),
                             .maxLen  = 2,
                             .timeout = BACK_IDLE_TMO,
                             .tocb    = back2idle},
                 getSecRecPrintTime, NULL);
    DEFINE_STRING(str, 4);
    uint8_t val = settings()->terminal.secReceiptPrintTime;
    U8_TO_STRING(&val, str);
    inmgr()->set(INPUT_TYPE_KEYPAD, str);
}

static void setMerchantPrintRec(void* arg) {
    ui_menu_set_checked(&uiMenu, uiMenu.idx);
    settings()->terminal.merchantRecPrint = !uiMenu.idx;
    settings()->save();
}

static void prnMerchRec() {
    MenuMgrCfg menuCfg = {
        .timeout   = BACK_IDLE_TMO,
        .onTimeOut = back2idle,
        .onExit    = back2printSettings,
        .userData  = NULL,
        .ownsMenu  = false,
    };
    ui_menu_on_off(&uiMenu, disp()->screen, setMerchantPrintRec, NULL,
                   phraseGetDef(PHRASE_PRINT_MERCHANT_REC));
    ui_menu_set_checked(&uiMenu, !settings()->terminal.merchantRecPrint);
    menuMgr()->run(&uiMenu, NULL, &menuCfg);
}

static void setPrintModel(int idx, void* userData) {
    VAR_UNUSED(userData);

    ui_menu_set_checked(&uiMenu, idx);
    settings()->terminal.printModel = idx;
    settings()->save();
}

static void prnModel() {
    MenuMgrCfg menuCfg = {
        .timeout   = BACK_IDLE_TMO,
        .onTimeOut = back2idle,
        .onExit    = back2printSettings,
        .userData  = NULL,
        .ownsMenu  = false,
    };

    ui_menu_create(&uiMenu, disp()->screen, phraseGetDef(PHRASE_PRINT_MODEL));
    uiMenu.onlyCheckable = true;
    ui_menu_addItem(&uiMenu, phraseGetDef(PHRASE_WHITE_BCKGRND),
                    LV_TEXT_ALIGN_RIGHT, NULL, setPrintModel, NULL);
    ui_menu_addItem(&uiMenu, phraseGetDef(PHRASE_BLK_BCKGRND),
                    LV_TEXT_ALIGN_RIGHT, NULL, setPrintModel, NULL);
    ui_menu_set_checked(&uiMenu, settings()->terminal.printModel ? 1 : 0);
    menuMgr()->run(&uiMenu, NULL, &menuCfg);
}

static void receiptSettingCb(uint16_t idx, void* userData) {
    switch (idx) {
    case 0:
        autoPrint();
        break;
    case 1:
        secPrintTime();
        break;
    case 2:
        prnMerchRec();
        break;
    case 3:
        prnModel();
        break;

    default:
        break;
    }
}

static void receiptSettings() {
    ui_menu_create(&uiMenu, disp()->screen,
                   phraseGetDef(PHRASE_RECEIPT_SETTINGS));
    ui_menu_addItem(&uiMenu, phraseGetDef(receiptItemTxt[0]),
                    LV_TEXT_ALIGN_RIGHT, NULL, receiptSettingCb, NULL);
    ui_menu_addItem(&uiMenu, phraseGetDef(receiptItemTxt[1]),
                    LV_TEXT_ALIGN_RIGHT, NULL, receiptSettingCb, NULL);
    ui_menu_addItem(&uiMenu, phraseGetDef(receiptItemTxt[2]),
                    LV_TEXT_ALIGN_RIGHT, NULL, receiptSettingCb, NULL);
    ui_menu_addItem(&uiMenu, phraseGetDef(receiptItemTxt[3]),
                    LV_TEXT_ALIGN_RIGHT, NULL, receiptSettingCb, NULL);
    menuMgr()->run(&uiMenu, settingsState, &menuCfgBack2idleOBC);
}

/******************** screen light sub state **********************/
/*
 * Replace this body with the brightness hardware update used by lgtBarCB.
 * It receives the new value directly; no global brightBar is required.
 */
static void lightChanged(int32_t value, void* userData) {
    (void)value;
    (void)userData;
    OOP_CALL(sys(), setBrightness, value);
}

/* Match old EXIT behavior: BOTH Enter and Esc commit the displayed value. */
static void lightComplete(BarResult result, int32_t value, void* userData) {
    State* back = (State*)userData;
    (void)result;

    settings()->terminal.brightness = value;
    settings()->save();

    if (back)
        SM_GOTO(back);
}

/* Called by your settings menu's selection handler, not a State.enter. */
static void showLightSettings() {
    BarMgr* mgr = barmgr();
    if (!mgr)
        return false;

    BarCfg cfg = {
        .title      = phraseGetDef(PHRASE_DISP_LIGHT_ADJUST),
        .min        = 1,
        .max        = sys()->maxBright,
        .value      = settings()->terminal.brightness,
        .timeout    = 0, /* Adjust to project State.setTimeOut semantics. */
        .onChange   = lightChanged,
        .changeData = NULL,
    };

    mgr->run(&cfg, lightComplete, settingsState);
}

/******************** touch sub state **********************/

static void setTouchState(int idx, void* userData) {
    if (idx != 0 && idx != 1)
        return;
    settings()->terminal.touchEnable = !idx;
    settings()->save();
}

static void touchSettings() {
    ui_menu_on_off(&uiMenu, disp()->screen, setTouchState, NULL,
                   phraseGetDef(PHRASE_TOUCH_STATUS));
    int idx = settings()->terminal.touchEnable == true ? 0 : 1;
    ui_menu_set_checked(&uiMenu, idx);
    menuMgr()->run(&uiMenu, settingsState, &menuCfgBack2idleOBC);
}

/******************** date time sub state **********************/
// static TmsTimeSync* timeSync;

// static void timeSyncDone(TmsTimeSync* sync, TmsTimeSyncResult result,
//                          void* userData) {
//     const char* dateTime;
//     State*      state = (State*)userData;

//     if (result != TMS_TIME_SYNC_RESULT_OK) {
//         LOG_TRACE("Time sync failed: result=%d, serverCode=%d", result,
//                   sync->serverCode);
//         infoMgrsetCommon(state->parent, state->parent);
//         infoMgr()->run(INFO_ERROR, &infoFinishCtx,
//                        phraseGetDef(PHRASE_UNSUCCESSFUL_OPERATION), "");
//         return;
//     }

// dateTime = tmsTimeSyncGetDateTime(sync);

// if (dateTime != NULL) {
//     LOG_TRACE("Server time: %s", dateTime);
//     DateTime dt;
//     int      year, month, day, hour, minute, second;

//     sscanf(dateTime, "%d-%d-%d %d:%d:%d", &year, &month, &day, &hour,
//            &minute, &second);
//     snprintf(dt.date, sizeof(dt.date), "%d%d%d", year, month, day);
//     snprintf(dt.time, sizeof(dt.time), "%d%d%d", hour, minute, second);
//     LOG_TRACE("date = %s", dt.date);
//     LOG_TRACE("time = %s", dt.time);
//     OOP_CALL(sys(), setDateTime, &dt);
// }

// infoMgrsetCommon(state->parent, state->parent);
// infoMgr()->run(INFO_SUCCESS, &infoFinishCtx,
//                phraseGetDef(PHRASE_UPDATE_SUCCEED), "");
// }

#define TMS_HOST "sabztms.ir"
#define TMS_PORT 18094U

STATE_DEF_ENTER(DateTimeSettings) {
    // infoMgrsetCommon(state->parent, state->parent);
    // RETURN_IF_NULL(timeSync,
    //                infoMgr()->run(INFO_ERROR, &infoFinishCtx,
    //                               phraseGetDef(PHRASE_UNSUCCESSFUL_OPERATION),
    //                               ""););
    // tmsTimeSyncInit(timeSync, TMS_HOST, TMS_PORT, timeSyncDone, state);

    // TmsTimeSyncResult result;

    // result = tmsTimeSyncStart(timeSync);
    // infoMgrsetCommon(state->parent, state->parent);
    // RETURN_IF_NOT(result, TMS_TIME_SYNC_RESULT_OK, {
    //     LOG_TRACE("Could not start time sync: %d", result);
    //     infoMgr()->run(INFO_ERROR, &infoFinishCtx,
    //                    phraseGetDef(PHRASE_UNSUCCESSFUL_OPERATION), "");
    // });

    // SHOW_INFO(INFO_WAITING, "لطفا منتظر بمانید", "");
}

STATE_DEF_EXIT(DateTimeSettings) {}

STATE_DEF_HANDLE(DateTimeSettings, KeypadEvent) {
    if (ev->key == KEY_ESC) {
        infoMgrsetCommon(state->parent, state->parent);
        infoMgr()->run(INFO_ERROR, &infoFinishCtx, "خطا در به روز رسانی", "");
    }
}

static void DateTimeSettings(State* parent) {}

/******************** Settings sub state **********************/

static void settingMenuCb(uint16_t idx, void* userData) {
    switch (idx) {
    case SET_ITEM_SOUND:
        soundSettings();
        break;
    case SET_ITEM_ENERGY:
        energySettings();
        break;
    case SET_ITEM_RECEIPT:
        receiptSettings();
        break;
    case SET_ITEM_SCR_LIGHT:
        showLightSettings();
        break;
    case SET_ITEM_TOUCH:
        touchSettings();
        break;
    case SET_ITEM_DATE_TIME:
        break;

    default:
        break;
    }
}

static void createUi() {
    ui_menu_create(&uiMenu, disp()->screen, phraseGetDef(PHRASE_SETTINGS));

    ui_menu_addItem(&uiMenu, phraseGetDef(PHRASE_SOUND_SETTINGS),
                    LV_TEXT_ALIGN_RIGHT, NULL, settingMenuCb, NULL);
    ui_menu_addItem(&uiMenu, phraseGetDef(PHRASE_ENERGY_SAVING),
                    LV_TEXT_ALIGN_RIGHT, NULL, settingMenuCb, NULL);
    ui_menu_addItem(&uiMenu, phraseGetDef(PHRASE_RECEIPT_SETTINGS),
                    LV_TEXT_ALIGN_RIGHT, NULL, settingMenuCb, NULL);
    ui_menu_addItem(&uiMenu, phraseGetDef(PHRASE_SCR_BRIGHTNESS),
                    LV_TEXT_ALIGN_RIGHT, NULL, settingMenuCb, NULL);

    ui_menu_addItem(&uiMenu, phraseGetDef(PHRASE_TOUCH_STATUS),
                    LV_TEXT_ALIGN_RIGHT, NULL, settingMenuCb, NULL);
    ui_menu_addItem(&uiMenu, phraseGetDef(PHRASE_DT_UPDATING),
                    LV_TEXT_ALIGN_RIGHT, NULL, settingMenuCb, NULL);
}

STATE_DEF_ENTER(Settings) {
    createUi();
    menuMgr()->run(&uiMenu, merchant, &menuCfgBack2idleOBC);
}

OOP_CTOR(Settings, State* parent, const char* name) {
    OOP_CALL_CTOR(State, self, parent, name);
    self->base.vtable.enter = STATE_ENTER(Settings);

    settingsState = self;
    merchant      = parent;
}