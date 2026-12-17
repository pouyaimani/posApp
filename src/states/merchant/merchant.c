#include "merchant.h"
#include "states/states.h"
#include "logger.h"
#include "display.h"
#include "eventAll.h"
#include "assets.h"
#include "ui/menu.h"
#include "sys/sys.h"
#include "storage/storage.h"
#include "settings/settings.h"
#include "phrases/phrases.h"
#include "ui/infoPage.h"
#include "inputMgr/inputMgr.h"
#include "menuMgr/menuMgr.h"
#include "infoMgr/infoMgr.h"
#include "pinMgr/pinMgr.h"

typedef enum {
    SUBS_REPORTS = 0,
    SUBS_SHIFT,
    SUBS_MERCHANT_DATA,
    SUBS_OTHER_PROJECTS,
    SUBS_SETTINGS,
    SUBS_CONNECTIONS,
    SUBS_CHANGE_MERCHANT_PIN,
    SUBS_ALL
} SubStates_t;

static State* stateParent;

static Menu* menu;

InputCfg inCfgEnterPin = {.type    = INPUT_TYPE_KEYPAD,
                          .mode    = INMD_ENTER_PIN,
                          .info    = "",
                          .maxLen  = LEN_MAX_PASSWORD,
                          .minLen  = LEN_MAX_PASSWORD,
                          .timeout = BACK_IDLE_TMO,
                          .tocb    = back2idle};

void        onShift();
static void createMerchantMenuUi();
void        onSupporter();

static void infoDoneBack(InfoResult res, void* arg) {
    (void)res;
    CallBackNoArg_t cb = arg;
    cb();
}

/******************** Merchant menu sub state **********************/

static const Phrases_t dsc[SUBS_ALL] = {PHRASE_REPORT,
                                        PHRASE_SHIFT,
                                        PHRASE_MERCHANT_INFO,
                                        PHRASE_SPECEFIC_PROJECT,
                                        PHRASE_SETTINGS,
                                        PHRASE_CONNECTION,
                                        PHRASE_MERCHANT_PIN_CHANGE};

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

void updateDone(InfoResult result, void* userData) { onMerchant(); }

static bool updatePin(const char* pin, uint16_t len, void* userData) {
    snprintf(settings()->terminal.merchantPin, LEN_MERCHANT_PIN + 1, "%s", pin);
    return (settings()->save() == ERR_OK);
}

static void onChangeDone(PinMgrResult result, const char* pin, uint16_t len,
                         void* userData) {
    LOG_TRACE("Change pin result = %d, pin = %s", result, pin);
    memset(&infoFinishCtx, 0, sizeof(InfoFinishCtx));
    infoFinishCtx.done = updateDone;
    switch (result) {
    case PIN_MGR_INVALID:
        infoMgr()->run(INFO_ERROR, &infoFinishCtx,
                       phraseGetDef(PHRASE_INCORRECT_PASSWORD), "");
        break;
    case PIN_MGR_CHANGED:
        infoMgr()->run(INFO_SUCCESS, &infoFinishCtx,
                       phraseGetDef(PHRASE_PIN_CHANGED_SUC), "");
        break;
    case PIN_MGR_MISMATCH:
        infoMgr()->run(INFO_ERROR, &infoFinishCtx,
                       phraseGetDef(PHRASE_PIN_CONFIRM_ERR), "");
        break;
    case PIN_MGR_UPDATE_FAILED:
        infoMgr()->run(INFO_ERROR, &infoFinishCtx,
                       phraseGetDef(PHRASE_UNSUCCESSFUL_OPERATION), "");
        break;
    case PIN_MGR_ERROR:
    case PIN_MGR_CANCELED:
    case PIN_MGR_TIMEOUT:
    default:
        onMerchant();
        break;
    }
}

static void changePin() {
    PinMgrChangeCfg cfg = {
        .current = inCfgEnterPin,
        .newPin  = inCfgEnterPin,
        .confirm = inCfgEnterPin,
    };

    cfg.current.title = phraseGetDef(PHRASE_CURRENT_PIN);
    cfg.newPin.title  = phraseGetDef(PHRASE_NEW_PIN);
    cfg.confirm.title = phraseGetDef(PHRASE_REPEAT_NEW_PIN);

    inCfgEnterPin.title = phraseGetDef(PHRASE_PASS_ENTRY);
    pinMgr()->changePin(&cfg, verifyPin, NULL, updatePin, NULL, onChangeDone,
                        NULL);
}

static void infoDone(InfoResult res, void* arg) { onSupporter(); }

static void onPinDone(PinMgrResult result, const char* pin, uint16_t len,
                      void* userData) {
    switch (result) {
    case PIN_MGR_VALID:
        onMerchant();
        break;

    case PIN_MGR_INVALID:
        uint8_t attempts = pinGuard()->getRemainingAttempts(PIN_GUARD_MERCHANT);
        DEFINE_STRING(txt, 64);
        snprintf(txt, sizeof(txt), "بار دیگر فرصت دارید %d", attempts);
        infoMgr()->run(INFO_ERROR, &(InfoFinishCtx){.done = infoDone},
                       phraseGetDef(PHRASE_INCORRECT_PASSWORD), txt);
        break;
    case PIN_MGR_LOCKED:
        infoMgr()->run(INFO_ERROR, &(InfoFinishCtx){.done = infoDone},
                       phraseGetDef(PHRASE_PIN_LOCKED),
                       phraseGetDef(PHRASE_RESET_PIN_MSG));
        break;

    case PIN_MGR_GUARD_ERROR:
        infoMgr()->run(INFO_ERROR, &(InfoFinishCtx){.done = infoDone},
                       phraseGetDef(PHRASE_PIN_GUARD_ERR),
                       phraseGetDef(PHRASE_CALL_SUPPORTER));
        break;

    case PIN_MGR_CANCELED:
    case PIN_MGR_TIMEOUT:

    default:
        SM_GOTO(STATE_IDLE);
        break;
    }
}

void enterMerchantPin() {
    inCfgEnterPin.title = phraseGetDef(PHRASE_PASS_ENTRY);
    pinMgr()->runVerified(&inCfgEnterPin, PIN_GUARD_MERCHANT, verifyPin, NULL,
                          onPinDone, NULL);
}

/******************** Merchant data sub state **********************/

static void merchantData() {
    infoMgr()->runDevInfo(
        &(InfoFinishCtx){.done = infoDoneBack, .userData = onMerchant});
}

static void onMenuSelect(uint16_t idx, void* userData) {
    switch (idx) {
    case SUBS_REPORTS:
        onReports();
        break;
    case SUBS_SHIFT:
        onShift();
        break;
    case SUBS_MERCHANT_DATA:
        merchantData();
        break;
    case SUBS_OTHER_PROJECTS:
        onOtherProejects();
        break;
    case SUBS_SETTINGS:
        onSettings();
        break;
    case SUBS_CONNECTIONS:
        SM_GOTO(getState(STATE_ID_CONNECTIONS));
        break;
    case SUBS_CHANGE_MERCHANT_PIN:
        changePin();
        break;

    default:
        break;
    }
}

static void createMerchantMenuUi() {
    menu = MEM_ALLOC(sizeof(*menu));
    ui_menu_create(menu, disp()->screen, phraseGetDef(PHRASE_MERCHANT));
    for (uint8_t i = 0; i < SUBS_ALL; i++) {
        ui_menu_addItem(menu, phraseGetDef(dsc[i]), LV_TEXT_ALIGN_RIGHT, NULL,
                        onMenuSelect, NULL);
    }
}

void onMerchant() {
    createMerchantMenuUi();
    menuMgr()->run(menu, NULL,
                   &(MenuMgrCfg){
                       .timeout   = BACK_IDLE_TMO,
                       .onTimeOut = back2idle,
                       .onExit    = onSupporter,
                       .userData  = NULL,
                       .ownsMenu  = true,
                   });
}