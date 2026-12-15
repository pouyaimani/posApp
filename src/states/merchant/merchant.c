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

static SubState* subStates[SUBS_ALL];

State* stateSettings;

static Menu* menu;

InputCfg inCfgEnterPin = {.type    = INPUT_TYPE_KEYPAD,
                          .mode    = INMD_ENTER_PIN,
                          .info    = "",
                          .maxLen  = LEN_MAX_PASSWORD,
                          .minLen  = LEN_MAX_PASSWORD,
                          .timeout = BACK_IDLE_TMO,
                          .tocb    = back2idle};

/******************** Merchant menu sub state **********************/

static const Phrases_t dsc[SUBS_ALL] = {PHRASE_REPORT,
                                        PHRASE_SHIFT,
                                        PHRASE_MERCHANT_INFO,
                                        PHRASE_SPECEFIC_PROJECT,
                                        PHRASE_SETTINGS,
                                        PHRASE_CONNECTION,
                                        PHRASE_MERCHANT_PIN_CHANGE};

static void changePin();

static void createMerchantMenuUi() {
    menu = MEM_ALLOC(sizeof(*menu));
    ui_menu_create(menu, disp()->screen, phraseGetDef(PHRASE_MERCHANT));
    for (uint8_t i = 0; i < SUBS_CHANGE_MERCHANT_PIN; i++) {
        ui_menu_addItem(menu, phraseGetDef(dsc[i]), LV_TEXT_ALIGN_RIGHT,
                        subStates[i], NULL, NULL);
    }
    ui_menu_addItem(menu, phraseGetDef(PHRASE_MERCHANT_PIN_CHANGE),
                    LV_TEXT_ALIGN_RIGHT, NULL, changePin, NULL);
}

static bool validatePass(char* pass0, char* pass1, uint8_t len) {
    for (size_t i = 0; i < len; i++) {
        if (pass0[i] != pass1[i]) {
            return false;
        }
    }
    return true;
}

static void goToMerchantMenu() {
    createMerchantMenuUi();
    menuMgr()->run(menu, getState(STATE_ID_SUPPORTER), &menuCfgBack2idleOBM);
}

static bool verifyPin(const char* pin, uint16_t len, void* userData) {
    return validatePass(settings()->terminal.merchantPin, pin, len);
}

void updateDone(InfoResult result, void* userData) { goToMerchantMenu(); }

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
        goToMerchantMenu();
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

static void onPinDone(PinMgrResult result, const char* pin, uint16_t len,
                      void* userData) {
    infoMgrsetCommon(getState(STATE_ID_SUPPORTER),
                     getState(STATE_ID_SUPPORTER));
    switch (result) {
    case PIN_MGR_VALID:
        goToMerchantMenu();
        break;

    case PIN_MGR_INVALID:
        uint8_t attempts = pinGuard()->getRemainingAttempts(PIN_GUARD_MERCHANT);
        DEFINE_STRING(txt, 64);
        snprintf(txt, sizeof(txt), "بار دیگر فرصت دارید %d", attempts);
        infoMgr()->run(INFO_ERROR, &infoFinishCtx,
                       phraseGetDef(PHRASE_INCORRECT_PASSWORD), txt);
        break;
    case PIN_MGR_LOCKED:
        infoMgr()->run(INFO_ERROR, &infoFinishCtx,
                       phraseGetDef(PHRASE_PIN_LOCKED),
                       phraseGetDef(PHRASE_RESET_PIN_MSG));
        break;

    case PIN_MGR_GUARD_ERROR:
        infoMgr()->run(INFO_ERROR, &infoFinishCtx,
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

STATE_DEF_ENTER(Merchant) {
    goToMerchantMenu();
    OOP_CALL(getState(STATE_ID_SETTINGS), setPrev, state);
}

void enterMerchantPin() {
    inCfgEnterPin.title = phraseGetDef(PHRASE_PASS_ENTRY);
    pinMgr()->runVerified(&inCfgEnterPin, PIN_GUARD_MERCHANT, verifyPin, NULL,
                          onPinDone, NULL);
}

/******************** Merchant data sub state **********************/

STATE_DEF_ENTER(MerchantData) {
    infoMgrsetCommon(state->parent, state->parent);
    infoMgr()->runDevInfo(&infoFinishCtx);
}

OOP_CTOR(MerchantData, State* parent, const char* name) {
    OOP_CALL_CTOR(State, self, parent, "Merchant Data");
    self->base.vtable.enter = STATE_ENTER(MerchantData);
}

/******************************************************************/

OOP_CTOR(Merchant, State* parent, const char* name) {
    OOP_CALL_CTOR(State, self, parent, name);
    self->base.vtable.enter     = STATE_ENTER(Merchant);
    subStates[SUBS_CONNECTIONS] = (Connections*)MEM_ALLOC(sizeof(Connections));
    OOP_CALL_CTOR(Connections, subStates[SUBS_CONNECTIONS], self,
                  "connections");
    subStates[SUBS_SETTINGS] = getState(STATE_ID_SETTINGS);
    OOP_CALL_CTOR(Settings, subStates[SUBS_SETTINGS], self, "settings");
    subStates[SUBS_REPORTS] = (Reports*)MEM_ALLOC(sizeof(Reports));
    OOP_CALL_CTOR(Reports, subStates[SUBS_REPORTS], self, "reports");
    subStates[SUBS_SHIFT] = (Shift*)MEM_ALLOC(sizeof(Shift));
    OOP_CALL_CTOR(Shift, subStates[SUBS_SHIFT], self, "shift");
    subStates[SUBS_OTHER_PROJECTS] =
        (OtherProjects*)MEM_ALLOC(sizeof(OtherProjects));
    OOP_CALL_CTOR(OtherProjects, subStates[SUBS_OTHER_PROJECTS], self,
                  "other projects");
    subStates[SUBS_MERCHANT_DATA] =
        (MerchantData*)MEM_ALLOC(sizeof(MerchantData));
    OOP_CALL_CTOR(MerchantData, subStates[SUBS_MERCHANT_DATA], self,
                  "merchant data");

    self->subState.connection           = subStates[SUBS_CONNECTIONS];
    self->subState.settings             = subStates[SUBS_SETTINGS];
    self->subState.reports              = subStates[SUBS_REPORTS];
    self->subState.shifts               = subStates[SUBS_SHIFT];
    self->subState.otherProjects        = subStates[SUBS_OTHER_PROJECTS];
    subStates[SUBS_CHANGE_MERCHANT_PIN] = NULL;
}