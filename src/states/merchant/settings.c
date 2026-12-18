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
#include "tms/timeSync/timeSync.h"

static char* inputStr;
#define INPUT_SIZE 64

#define TMS_HOST "sabztms.ir"
#define TMS_PORT 18094U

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
static Menu*  uiMenu;

static void back2merchant() {
    if (uiMenu) {
        MEM_FREE(uiMenu);
    }
    onMerchant();
}

static void infoDoneBack(InfoResult res, void* arg) {
    CallBackNoArg_t cb = arg;
    cb();
}

/******************** sound sub state **********************/

static void soundChanged(int32_t value, void* userData) {
    (void)value;
    (void)userData;
    settings()->terminal.devVolume = value;
}

/* Match old EXIT behavior: BOTH Enter and Esc commit the displayed value. */
static void soundComplete(BarResult result, int32_t value, void* userData) {
    (void)result;
    (void)userData;
    (void)value;

    settings()->save();

    onSettings();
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

    mgr->run(&cfg, soundComplete, NULL);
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
        infoMgr()->run(INFO_WARNING, &(InfoFinishCtx){.done = energyErrCb},
                       phraseGetDef(PHRASE_INVALID_INPUT), "");
        return;
    }
    settings()->terminal.powerOffTimeOut = val;
    settings()->save();
    infoMgr()->run(
        INFO_SUCCESS,
        &(InfoFinishCtx){.done = infoDoneBack, .userData = onSettings},
        phraseGetDef(PHRASE_SUC_DONME), "");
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
    infoMgr()->run(
        INFO_SUCCESS,
        &(InfoFinishCtx){.done = infoDoneBack, .userData = onSettings},
        phraseGetDef(PHRASE_SUC_DONME), "");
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
    inmgr()->run(&(InputCfg){.type           = INPUT_TYPE_KEYPAD,
                             .mode           = INMD_ENTER_NUMBERS,
                             .title          = phraseGetDef(phrase),
                             .info           = phraseGetDef(PHRASE_MINUTE),
                             .maxLen         = 2,
                             .timeout        = BACK_IDLE_TMO,
                             .tocb           = back2idle,
                             .statusBarTitle = phraseGetDef(phrase)},
                 inputComplete, &inFinishCtx);
    DEFINE_STRING(str, 4);
    U8_TO_STRING(&val, str);
    inmgr()->set(INPUT_TYPE_KEYPAD, str);
}

static void energySettings() {
    uiMenu = MEM_ALLOC(sizeof(*uiMenu));
    if (!uiMenu) {
        LOG_ERROR("settings: allocating memory failed.");
        onMerchant();
        return;
    }
    ui_menu_create(uiMenu, disp()->screen, phraseGetDef(PHRASE_ENERGY_SAVING));
    ui_menu_addItem(uiMenu, phraseGetDef(PHRASE_ENERGI_SAVING_RANGE),
                    LV_TEXT_ALIGN_RIGHT, NULL, energySettingsCb, NULL);
    ui_menu_addItem(uiMenu, phraseGetDef(PHRASE_OFF_RANGE), LV_TEXT_ALIGN_RIGHT,
                    NULL, energySettingsCb, NULL);
    menuMgr()->run(uiMenu, NULL,
                   &(MenuMgrCfg){
                       .timeout   = BACK_IDLE_TMO,
                       .onTimeOut = back2idle,
                       .onExit    = onSettings,
                       .userData  = NULL,
                       .ownsMenu  = true,
                   });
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
    ui_menu_set_checked(uiMenu, uiMenu->idx);
    settings()->terminal.autoPrint = !uiMenu->idx;
    settings()->save();
}

static void autoPrint() {
    uiMenu = MEM_ALLOC(sizeof(*uiMenu));
    if (!uiMenu) {
        LOG_ERROR("settings: allocating memory failed.");
        onMerchant();
        return;
    }

    ui_menu_on_off(uiMenu, disp()->screen, setAutoPrintRec, NULL,
                   phraseGetDef(PHRASE_AUTO_PRINT));
    ui_menu_set_checked(uiMenu, !settings()->terminal.autoPrint);
    menuMgr()->run(uiMenu, NULL,
                   &(MenuMgrCfg){
                       .timeout   = BACK_IDLE_TMO,
                       .onTimeOut = back2idle,
                       .onExit    = back2printSettings,
                       .userData  = NULL,
                       .ownsMenu  = true,
                   });
}

static void getSecRecPrintTime(InputResult result, void* userData) {
    if (result == INPUT_RES_FINISHED) {
        uint8_t val;
        STRING_TO_U8(inmgr()->input, &val);
        settings()->terminal.secReceiptPrintTime = val;
        settings()->save();
        infoMgr()->run(INFO_SUCCESS,
                       &(InfoFinishCtx){.done     = infoDoneBack,
                                        .userData = back2printSettings},
                       phraseGetDef(PHRASE_SUC_DONME), "");
    } else
        back2printSettings(NULL);
}

static void secPrintTime() {
    inmgr()->run(
        &(InputCfg){.type           = INPUT_TYPE_KEYPAD,
                    .mode           = INMD_ENTER_NUMBERS,
                    .title          = phraseGetDef(PHRASE_SEC_REC_TIME),
                    .info           = phraseGetDef(PHRASE_SECOND),
                    .maxLen         = 2,
                    .timeout        = BACK_IDLE_TMO,
                    .tocb           = back2idle,
                    .statusBarTitle = phraseGetDef(PHRASE_SEC_REC_TIME)},
        getSecRecPrintTime, NULL);
    DEFINE_STRING(str, 4);
    uint8_t val = settings()->terminal.secReceiptPrintTime;
    U8_TO_STRING(&val, str);
    inmgr()->set(INPUT_TYPE_KEYPAD, str);
}

static void setMerchantPrintRec(void* arg) {
    ui_menu_set_checked(uiMenu, uiMenu->idx);
    settings()->terminal.merchantRecPrint = !uiMenu->idx;
    settings()->save();
}

static void prnMerchRec() {
    uiMenu = MEM_ALLOC(sizeof(*uiMenu));
    if (!uiMenu) {
        LOG_ERROR("settings: allocating memory failed.");
        onMerchant();
        return;
    }

    ui_menu_on_off(uiMenu, disp()->screen, setMerchantPrintRec, NULL,
                   phraseGetDef(PHRASE_PRINT_MERCHANT_REC));
    ui_menu_set_checked(uiMenu, !settings()->terminal.merchantRecPrint);
    menuMgr()->run(uiMenu, NULL,
                   &(MenuMgrCfg){
                       .timeout   = BACK_IDLE_TMO,
                       .onTimeOut = back2idle,
                       .onExit    = back2printSettings,
                       .userData  = NULL,
                       .ownsMenu  = true,
                   });
}

static void setPrintModel(int idx, void* userData) {
    VAR_UNUSED(userData);

    ui_menu_set_checked(uiMenu, idx);
    settings()->terminal.printModel = idx;
    settings()->save();
}

static void prnModel() {
    uiMenu = MEM_ALLOC(sizeof(*uiMenu));
    if (!uiMenu) {
        LOG_ERROR("settings: allocating memory failed.");
        onMerchant();
        return;
    }

    ui_menu_create(uiMenu, disp()->screen, phraseGetDef(PHRASE_PRINT_MODEL));
    uiMenu->onlyCheckable = true;
    ui_menu_addItem(uiMenu, phraseGetDef(PHRASE_WHITE_BCKGRND),
                    LV_TEXT_ALIGN_RIGHT, NULL, setPrintModel, NULL);
    ui_menu_addItem(uiMenu, phraseGetDef(PHRASE_BLK_BCKGRND),
                    LV_TEXT_ALIGN_RIGHT, NULL, setPrintModel, NULL);
    ui_menu_set_checked(uiMenu, settings()->terminal.printModel ? 1 : 0);
    menuMgr()->run(uiMenu, NULL,
                   &(MenuMgrCfg){
                       .timeout   = BACK_IDLE_TMO,
                       .onTimeOut = back2idle,
                       .onExit    = back2printSettings,
                       .userData  = NULL,
                       .ownsMenu  = true,
                   });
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
    uiMenu = MEM_ALLOC(sizeof(*uiMenu));
    if (!uiMenu) {
        LOG_ERROR("settings: allocating memory failed.");
        onMerchant();
        return;
    }
    ui_menu_create(uiMenu, disp()->screen,
                   phraseGetDef(PHRASE_RECEIPT_SETTINGS));
    ui_menu_addItem(uiMenu, phraseGetDef(receiptItemTxt[0]),
                    LV_TEXT_ALIGN_RIGHT, NULL, receiptSettingCb, NULL);
    ui_menu_addItem(uiMenu, phraseGetDef(receiptItemTxt[1]),
                    LV_TEXT_ALIGN_RIGHT, NULL, receiptSettingCb, NULL);
    ui_menu_addItem(uiMenu, phraseGetDef(receiptItemTxt[2]),
                    LV_TEXT_ALIGN_RIGHT, NULL, receiptSettingCb, NULL);
    ui_menu_addItem(uiMenu, phraseGetDef(receiptItemTxt[3]),
                    LV_TEXT_ALIGN_RIGHT, NULL, receiptSettingCb, NULL);
    menuMgr()->run(uiMenu, NULL,
                   &(MenuMgrCfg){
                       .timeout   = BACK_IDLE_TMO,
                       .onTimeOut = back2idle,
                       .onExit    = onSettings,
                       .userData  = NULL,
                       .ownsMenu  = true,
                   });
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
    (void)result;
    (void)userData;
    (void)value;

    settings()->terminal.brightness = value;
    settings()->save();

    onSettings();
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

    mgr->run(&cfg, lightComplete, NULL);
}

/******************** touch sub state **********************/

static void setTouchState(int idx, void* userData) {
    if (idx != 0 && idx != 1)
        return;
    settings()->terminal.touchEnable = !idx;
    settings()->save();
}

static void touchSettings() {
    uiMenu = MEM_ALLOC(sizeof(*uiMenu));
    if (!uiMenu) {
        LOG_ERROR("settings: allocating memory failed.");
        onMerchant();
        return;
    }
    ui_menu_on_off(uiMenu, disp()->screen, setTouchState, NULL,
                   phraseGetDef(PHRASE_TOUCH_STATUS));
    int idx = settings()->terminal.touchEnable == true ? 0 : 1;
    ui_menu_set_checked(uiMenu, idx);
    menuMgr()->run(uiMenu, NULL,
                   &(MenuMgrCfg){
                       .timeout   = BACK_IDLE_TMO,
                       .onTimeOut = back2idle,
                       .onExit    = onSettings,
                       .userData  = NULL,
                       .ownsMenu  = true,
                   });
}

void tmsTimeSyncDone(TmsTimeSyncResult res, void* user) {
    if (res == TMS_TIME_SYNC_OK) {
        TmsServerDateTime* sdt = (TmsServerDateTime*)user;
        DateTime           dt;
        snprintf(dt.date, sizeof(dt.date), "%d%d%d", sdt->year, sdt->month,
                 sdt->day);
        snprintf(dt.time, sizeof(dt.time), "%d%d%d", sdt->hour, sdt->minute,
                 sdt->second);
        LOG_TRACE("date = %s", dt.date);
        LOG_TRACE("time = %s", dt.time);
        OOP_CALL(sys(), setDateTime, &dt);
        infoMgr()->run(
            INFO_SUCCESS,
            &(InfoFinishCtx){.done = infoDoneBack, .userData = onSettings},
            phraseGetDef(PHRASE_TMS_TIME_SYNCED), "");
    } else {
        infoMgr()->run(
            INFO_ERROR,
            &(InfoFinishCtx){.done = infoDoneBack, .userData = onSettings},
            phraseGetDef(PHRASE_TMS_UPDATE_ERR), "");
    }
}

static void syncTime() {
    if (tmsTimeSyncStart(TMS_HOST, TMS_PORT, tmsTimeSyncDone) !=
        HTTP_CLIENT_OK) {
        infoMgr()->run(
            INFO_ERROR,
            &(InfoFinishCtx){.done = infoDoneBack, .userData = onSettings},
            phraseGetDef(PHRASE_TMS_UPDATE_ERR), "");
        return;
    }
    // SHOW_INFO(INFO_WAITING, phraseGetDef(PHRASE_CONNECTIING),
    //           phraseGetDef(PHRASE_PLEASE_WAIT));
}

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
        syncTime();
        break;

    default:
        break;
    }
}

static void createUi() {
    ui_menu_create(uiMenu, disp()->screen, phraseGetDef(PHRASE_SETTINGS));

    ui_menu_addItem(uiMenu, phraseGetDef(PHRASE_SOUND_SETTINGS),
                    LV_TEXT_ALIGN_RIGHT, NULL, settingMenuCb, NULL);
    ui_menu_addItem(uiMenu, phraseGetDef(PHRASE_ENERGY_SAVING),
                    LV_TEXT_ALIGN_RIGHT, NULL, settingMenuCb, NULL);
    ui_menu_addItem(uiMenu, phraseGetDef(PHRASE_RECEIPT_SETTINGS),
                    LV_TEXT_ALIGN_RIGHT, NULL, settingMenuCb, NULL);
    ui_menu_addItem(uiMenu, phraseGetDef(PHRASE_SCR_BRIGHTNESS),
                    LV_TEXT_ALIGN_RIGHT, NULL, settingMenuCb, NULL);

    ui_menu_addItem(uiMenu, phraseGetDef(PHRASE_TOUCH_STATUS),
                    LV_TEXT_ALIGN_RIGHT, NULL, settingMenuCb, NULL);
    ui_menu_addItem(uiMenu, phraseGetDef(PHRASE_DT_UPDATING),
                    LV_TEXT_ALIGN_RIGHT, NULL, settingMenuCb, NULL);
}

void onSettings() {
    uiMenu = MEM_ALLOC(sizeof(*uiMenu));
    if (!uiMenu) {
        LOG_ERROR("settings: allocating memory failed.");
        onMerchant();
        return;
    }
    createUi();
    menuMgr()->run(uiMenu, NULL,
                   &(MenuMgrCfg){
                       .timeout   = BACK_IDLE_TMO,
                       .onTimeOut = back2idle,
                       .onExit    = back2merchant,
                       .userData  = NULL,
                       .ownsMenu  = true,
                   });
}

void onSettingsWithCb(CallBack_t cb) {
    uiMenu = MEM_ALLOC(sizeof(*uiMenu));
    if (!uiMenu) {
        LOG_ERROR("settings: allocating memory failed.");
        onMerchant();
        return;
    }
    createUi();
    menuMgr()->run(uiMenu, NULL,
                   &(MenuMgrCfg){
                       .timeout   = BACK_IDLE_TMO,
                       .onTimeOut = back2idle,
                       .onExit    = cb,
                       .userData  = NULL,
                       .ownsMenu  = true,
                   });
}