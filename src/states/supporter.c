#include "supporter.h"
#include "states.h"
#include "logger.h"
#include "display.h"
#include "eventAll.h"
#include "assets.h"
#include "ui/menu.h"
#include "sys/sys.h"
#include "merchant/merchant.h"
#include "supervisor/supervisor.h"
#include "phrases/phrases.h"
#include "ui/infoPage.h"
#include "menuMgr/menuMgr.h"
#include "menuMgr/menuMgr.h"
#include "supervisorPwd/passwordMgr.h"
#include "inputMgr/inputMgr.h"
#include "infoMgr/infoMgr.h"

#define ITEM_CNT_MAX                4
#define SUPERVISOR_DEFAULT_PASSWORD "18273645"
#define SUPERVISOR_PASSWORD_LEN     8

static Menu* menu;

void onSupervisor();
void enterMerchantPin();

static void onCustomerCb(int idx, void* userData) {
    VAR_UNUSED(idx);
    VAR_UNUSED(userData);
    CardHolder* ch  = (CardHolder*)getState(STATE_ID_CARD_HOLDER);
    ch->isMagSwiped = false;
    SM_GOTO(getState(STATE_ID_CARD_HOLDER));
}

static void poweroff(void* arg) {
    VAR_UNUSED(arg);
    SHOW_INFO(INFO_WAITING, phraseGetDef(PHRASE_POWERING_OFF), "");
    infoPage()->forceUpdate();
    OOP_CALL(sys(), powerOff);
}

void onPoweroffCb(int idx, void* userData) {
    VAR_UNUSED(idx);
    VAR_UNUSED(userData);
    GOTO_DIAL(STATE_IDLE, STATE_IDLE, phraseGetDef(PHRASE_WANNA_EXIT), "",
              poweroff, NULL);
}

static void onMerchantCb(uint16_t idx, void* userData) {
    VAR_UNUSED(idx);
    VAR_UNUSED(userData);
    enterMerchantPin();
}

static bool validatePass(char* pass0, char* pass1, uint8_t len) {
    for (size_t i = 0; i < len; i++) {
        if (pass0[i] != pass1[i]) {
            return false;
        }
    }
    return true;
}

void onWrongPwd(InfoResult result, void* userData) {
    VAR_UNUSED(result);
    VAR_UNUSED(userData);
    onSupporter();
}

static void checkDefaultPassword() {
    bool isPassVlaid = validatePass(SUPERVISOR_DEFAULT_PASSWORD, inmgr()->input,
                                    SUPERVISOR_PASSWORD_LEN);
    if (isPassVlaid) {
        onSupervisor();
    } else {
        infoMgr()->run(INFO_ERROR, &(InfoFinishCtx){.done = onWrongPwd},
                       phraseGetDef(PHRASE_INCORRECT_PASSWORD), "");
    }
}

void pwdInputDone(InputResult result, void* userData) {
    VAR_UNUSED(userData);

    if (result == INPUT_RES_FINISHED) {
        const PasswordRequest request = {.role     = PASSWORD_ROLE_MANAGER,
                                         .password = inmgr()->input,
                                         .passwordLength =
                                             strlen(inmgr()->input)};

        PasswordResult_t pwdResult = passwordMgrVerify(&request);

        LOG_TRACE("PasswordMgr: verify result=%d, length=%u", (int)pwdResult,
                  (unsigned int)request.passwordLength);

        if (pwdResult == PASSWORD_RESULT_SUCCESS) {
            onSupervisor();
        } else {
            checkDefaultPassword();
        }

    } else if (result == INPUT_RES_CANCELED) {
        onSupporter();
    }
}

static void enterSupervisorPassword() {
    inmgr()->run(&(InputCfg){.type           = INPUT_TYPE_KEYPAD,
                             .mode           = INMD_ENTER_PIN,
                             .title          = phraseGetDef(PHRASE_ENTER_PIN),
                             .info           = "",
                             .maxLen         = 8,
                             .timeout        = BACK_IDLE_TMO,
                             .tocb           = back2idle,
                             .statusBarTitle = phraseGetDef(PHRASE_INP_PIN)},
                 pwdInputDone, NULL);
}

static void onSupervisorCb(uint16_t idx, void* userData) {
    VAR_UNUSED(idx);
    VAR_UNUSED(userData);

    PasswordResult_t result = passwordMgrInit();

    if (result != PASSWORD_RESULT_SUCCESS) {
        LOG_ERROR("PasswordMgr: initialization failed, result=%d", (int)result);
        return;
    }

    PasswordInputConfig config = {0};

    result = passwordMgrGetInputConfig(PASSWORD_ROLE_MANAGER, &config);

    if (result != PASSWORD_RESULT_SUCCESS) {
        LOG_ERROR("PasswordMgr: getInputConfig failed, result=%d", (int)result);
        return;
    }

    enterSupervisorPassword();
}

/******************** Power off sub state **********************/

void onSupporter() {
    menu = MEM_ALLOC(sizeof(*menu));

    ui_menu_create(menu, disp()->screen, phraseGetDef(PHRASE_MENU));
    ui_menu_addItem(menu, phraseGetDef(PHRASE_CUSTOMER), LV_TEXT_ALIGN_RIGHT,
                    NULL, onCustomerCb, NULL);
    ui_menu_addItem(menu, phraseGetDef(PHRASE_MERCHANT), LV_TEXT_ALIGN_RIGHT,
                    NULL, onMerchantCb, NULL);
    ui_menu_addItem(menu, phraseGetDef(PHRASE_SUPERVISOR), LV_TEXT_ALIGN_RIGHT,
                    NULL, onSupervisorCb, NULL);
    ui_menu_addItem(menu, phraseGetDef(PHRASE_TURN_OFF), LV_TEXT_ALIGN_RIGHT,
                    NULL, onPoweroffCb, NULL);
    menuMgr()->run(menu, STATE_IDLE, &menuCfgBack2idleOBM);
}