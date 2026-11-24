#include "supervisor.h"
#include "states/states.h"
#include "logger.h"
#include "display.h"
#include "eventAll.h"
#include "assets.h"
#include "ui/menu.h"
#include "sys/sys.h"
#include "storage/storage.h"
#include "utility/utility.h"
#include "common.h"
#include "settings/settings.h"
#include "phrases/phrases.h"
#include "ui/infoPage.h"
#include "inputMgr/inputMgr.h"
#include "upgrade.h"
#include "utility/convert.h"
#include "menuMgr/menuMgr.h"
#include "infoMgr/infoMgr.h"

typedef enum {
    SUBS_NET_SETTINGS = 0,
    SUBS_KEY_INJECTION,
    SUBS_CONFIGURATION,
    SUBS_FARA,
    SUBS_MERCHANT_PASS_RESET,
    SUBS_UPDATE_APP,
    SUBS_DEFAULT_SETTINGS,
    SUBS_ALL
} SubStates_t;

static const char* itemTxt[SUBS_ALL] = {
    PHRASE_NETWORK_SETTINGS,  PHRASE_KEY_INJECTION,
    PHRASE_CONFIGURATION,     PHRASE_FARA,
    PHRASE_RESET_MERCHAT_PIN, PHRASE_UPDATE_APP,
    PHRASE_DEFAULT_SETTINGS};

static SubState* subStates[SUBS_ALL];
static SubState* enterPass;
static SubState* supervisorMenu;
static SubState* changeMerPin;

static bool validatePass(char* pass0, char* pass1, uint8_t len) {
    for (size_t i = 0; i < len; i++) {
        if (pass0[i] != pass1[i]) {
            return false;
        }
    }
    return true;
}

/******************** Enter pass sub state **********************/
static SubState* checkPass;

STATE_DEF_ENTER(CheckPassword) {
    bool isPassVlaid = validatePass("123456789", inmgr()->input, 4);
    if (isPassVlaid) {
        SM_GOTO(supervisorMenu);
    } else {
        infoMgrsetCommon(getState(STATE_ID_SUPPORTER),
                         getState(STATE_ID_SUPPORTER));
        infoMgr()->run(INFO_ERROR, &infoFinishCtx,
                       phraseGetDef(PHRASE_INCORRECT_PASSWORD), "");
    }
}

STATE_DEF_ENTER(EnterPassword) {
    memset(&inFinishCtx, 0, sizeof(InputFinishCtx));
    inFinishCtx.onFinish = checkPass;
    inFinishCtx.onCancel = STATE_IDLE;
    inmgr()->run(&(InputCfg){.type           = INPUT_TYPE_KEYPAD,
                             .mode           = INMD_ENTER_PIN,
                             .title          = phraseGetDef(PHRASE_ENTER_PIN),
                             .info           = "",
                             .maxLen         = LEN_MAX_PASSWORD,
                             .timeout        = BACK_IDLE_TMO,
                             .tocb           = back2idle,
                             .statusBarTitle = phraseGetDef(PHRASE_INP_PIN)},
                 inputComplete, &inFinishCtx);
}

static void EnterPassword(State* parent) {
    enterPass = (SubState*)MEM_ALLOC(sizeof(SubState));
    OOP_CALL_CTOR(State, enterPass, parent, "enter password");
    enterPass->vtable.enter = STATE_ENTER(EnterPassword);

    checkPass = (SubState*)MEM_ALLOC(sizeof(SubState));
    OOP_CALL_CTOR(State, checkPass, parent, "check password");
    checkPass->vtable.enter = STATE_ENTER(CheckPassword);
}

static void D_EnterPassword() { MEM_FREE(enterPass); }

/******************** change merchant pin sub state **********************/
static SubState* checkPin;
static SubState* enterNewPin;
static SubState* reEnterNewPin;
static SubState* checkNewPin;

static char newPin[4 + 1];

STATE_DEF_ENTER(CheckPin) {
    bool isPassVlaid =
        validatePass(settings()->terminal.merchantPin, inmgr()->input, 4);
    if (isPassVlaid) {
        SM_GOTO(enterNewPin);
    } else {
        infoMgrsetCommon(supervisorMenu, supervisorMenu);
        infoMgr()->run(INFO_ERROR, &infoFinishCtx,
                       phraseGetDef(PHRASE_INCORRECT_PASSWORD), "");
    }
}

STATE_DEF_ENTER(EnterNewPin) {
    memset(&inFinishCtx, 0, sizeof(InputFinishCtx));
    inFinishCtx.onFinish = reEnterNewPin;
    inFinishCtx.onCancel = state->parent;
    inmgr()->run(&(InputCfg){.type           = INPUT_TYPE_KEYPAD,
                             .mode           = INMD_ENTER_PIN,
                             .title          = PHRASE_NEW_PIN,
                             .info           = PHRASE_NONE,
                             .maxLen         = LEN_MAX_PASSWORD,
                             .timeout        = BACK_IDLE_TMO,
                             .tocb           = back2idle,
                             .statusBarTitle = phraseGetDef(PHRASE_INP_PIN)},
                 inputComplete, &inFinishCtx);
}

STATE_DEF_ENTER(ReEnterNewPin) {
    for (size_t i = 0; i < 4; i++) {
        newPin[i] = inmgr()->input[i];
    }
    memset(&inFinishCtx, 0, sizeof(InputFinishCtx));
    inFinishCtx.onFinish = checkNewPin;
    inFinishCtx.onCancel = supervisorMenu;
    inmgr()->run(&(InputCfg){.type    = INPUT_TYPE_KEYPAD,
                             .mode    = INMD_ENTER_PIN,
                             .title   = phraseGetDef(PHRASE_REPEAT_NEW_PIN),
                             .info    = "",
                             .maxLen  = LEN_MAX_PASSWORD,
                             .timeout = BACK_IDLE_TMO,
                             .tocb    = back2idle,
                             .statusBarTitle = phraseGetDef(PHRASE_INP_PIN)},
                 inputComplete, &inFinishCtx);
    // GOTO_INPUT(supervisorMenu, checkNewPin,
    // phraseGetDef(PHRASE_REPEAT_NEW_PIN),
    //            "", 4, IN_MODE_PASSWORD, NULL);
}

STATE_DEF_ENTER(CheckNewPin) {
    bool isPassVlaid = validatePass(newPin, inmgr()->input, 4);
    if (isPassVlaid) {
        for (size_t i = 0; i < 4; i++) {
            settings()->terminal.merchantPin[i] = newPin[i];
        }
        settings()->save();
        infoMgrsetCommon(supervisorMenu, supervisorMenu);
        infoMgr()->run(INFO_SUCCESS, &infoFinishCtx,
                       phraseGetDef(PHRASE_PIN_CHANGED_SUC), "");
    } else {
        infoMgrsetCommon(supervisorMenu, supervisorMenu);
        infoMgr()->run(INFO_ERROR, &infoFinishCtx,
                       phraseGetDef(PHRASE_PIN_CONFIRM_ERR), "");
    }
}

STATE_DEF_ENTER(ChangeMerPin) {
    memset(&inFinishCtx, 0, sizeof(InputFinishCtx));
    inFinishCtx.onFinish = checkPin;
    inFinishCtx.onCancel = state->parent;
    inmgr()->run(&(InputCfg){.type           = INPUT_TYPE_KEYPAD,
                             .mode           = INMD_ENTER_PIN,
                             .title          = phraseGetDef(PHRASE_CURRENT_PIN),
                             .info           = "",
                             .maxLen         = LEN_MAX_PASSWORD,
                             .timeout        = BACK_IDLE_TMO,
                             .tocb           = back2idle,
                             .statusBarTitle = phraseGetDef(PHRASE_INP_PIN)},
                 inputComplete, &inFinishCtx);
    // GOTO_INPUT(state->parent, checkPin, phraseGetDef(PHRASE_CURRENT_PIN), "",
    // 4,
    //            IN_MODE_PASSWORD, NULL);
}

static void ChangeMerPin(State* parent) {
    // subStates[SUBS_CHANGE_MERCHANT_PIN] = (SubState
    // *)MEM_ALLOC(sizeof(SubState)); OOP_CALL_CTOR(State,
    // subStates[SUBS_CHANGE_MERCHANT_PIN], parent, "change merchant pin");
    // subStates[SUBS_CHANGE_MERCHANT_PIN]->vtable.enter =
    // STATE_ENTER(ChangeMerPin);

    // checkPin = (SubState *)MEM_ALLOC(sizeof(SubState));
    // OOP_CALL_CTOR(State, checkPin, subStates[SUBS_CHANGE_MERCHANT_PIN],
    // "change merchant pin"); checkPin->vtable.enter = STATE_ENTER(CheckPin);

    // enterNewPin = (SubState *)MEM_ALLOC(sizeof(SubState));
    // OOP_CALL_CTOR(State, enterNewPin, subStates[SUBS_CHANGE_MERCHANT_PIN],
    // "enter new merchant pin"); enterNewPin->vtable.enter =
    // STATE_ENTER(EnterNewPin);

    // reEnterNewPin = (SubState *)MEM_ALLOC(sizeof(SubState));
    // OOP_CALL_CTOR(State, reEnterNewPin, subStates[SUBS_CHANGE_MERCHANT_PIN],
    // "re enter new merchant pin"); reEnterNewPin->vtable.enter =
    // STATE_ENTER(ReEnterNewPin);

    // checkNewPin = (SubState *)MEM_ALLOC(sizeof(SubState));
    // OOP_CALL_CTOR(State, checkNewPin, subStates[SUBS_CHANGE_MERCHANT_PIN],
    // "check new merchant pin"); checkNewPin->vtable.enter =
    // STATE_ENTER(CheckNewPin);
}

/******************** Server settings sub state **********************/

static Menu*     serverSetMenu;
static SubState* enterIp;
static SubState* enterPort;
static SubState* enableSsl;
static SubState* enterServerId;
static SubState* getServerId;
static SubState* success;
static Menu*     sslMenu;

typedef enum {
    SERV_SET_MAIN = 0,
    SERV_SET_TMS,
    SERV_SET_SSL,
    SERV_SET_ALL
} ServerSetItemt_t;

static ServerSetItemt_t serverItem;
static char             ip[24];
static char             port[5];
static char             nii[5];

STATE_DEF_ENTER(EnterIp) {
    memset(&inFinishCtx, 0, sizeof(InputFinishCtx));
    inFinishCtx.onFinish = enterPort;
    inFinishCtx.onCancel = state->parent;
    inmgr()->run(&(InputCfg){.type    = INPUT_TYPE_KEYPAD,
                             .mode    = INMD_ENTER_IP,
                             .title   = phraseGetDef(PHRASE_ENTER_SERV_IP),
                             .info    = "",
                             .maxLen  = LEN_MAX_IP,
                             .timeout = BACK_IDLE_TMO,
                             .tocb    = back2idle,
                             .statusBarTitle = phraseGetDef(PHRASE_INP_IP)},
                 inputComplete, &inFinishCtx);
    inmgr()->set(INPUT_TYPE_KEYPAD, serverItem == SERV_SET_MAIN
                                        ? settings()->server.mainServerIp
                                        : settings()->server.tmsIp);
    inmgr()->commit(ip, NULL, sizeof(ip));
}

STATE_DEF_ENTER(EnterPort) {
    memset(&inFinishCtx, 0, sizeof(InputFinishCtx));
    inFinishCtx.onFinish =
        serverItem == SERV_SET_MAIN ? enterServerId : success;
    inFinishCtx.onCancel = state->parent;
    inmgr()->run(&(InputCfg){.type    = INPUT_TYPE_KEYPAD,
                             .mode    = INMD_ENTER_NUMBERS,
                             .title   = phraseGetDef(PHRASE_ENTER_SERV_PORT),
                             .info    = "",
                             .maxLen  = 4,
                             .timeout = BACK_IDLE_TMO,
                             .tocb    = back2idle,
                             .statusBarTitle = phraseGetDef(PHRASE_INP_IP)},
                 inputComplete, &inFinishCtx);
    inmgr()->commit(port, NULL, sizeof(port));
    intToStr(serverItem == SERV_SET_MAIN ? settings()->server.mainServerPort
                                         : settings()->server.tmsPort,
             port, sizeof(port));
    inmgr()->set(INPUT_TYPE_KEYPAD, port);
}

STATE_DEF_ENTER(EnterServerId) {
    memset(&inFinishCtx, 0, sizeof(InputFinishCtx));
    inFinishCtx.onFinish = success;
    inFinishCtx.onCancel = state->parent;
    inmgr()->run(&(InputCfg){.type    = INPUT_TYPE_KEYPAD,
                             .mode    = INMD_ENTER_NUMBERS,
                             .title   = phraseGetDef(PHRASE_ENTER_SERV_ID),
                             .info    = "",
                             .maxLen  = 4,
                             .timeout = BACK_IDLE_TMO,
                             .tocb    = back2idle,
                             .statusBarTitle = phraseGetDef(PHRASE_INP_IP)},
                 inputComplete, &inFinishCtx);
    inmgr()->commit(nii, NULL, sizeof(nii));
    intToStr(settings()->server.mainServerNii, nii, sizeof(nii));
    inmgr()->set(INPUT_TYPE_KEYPAD, nii);
}

static void changeSSLstatuse(int idx, void* userData) {
    VAR_UNUSED(userData);
    settings()->server.sslEn = !(idx);
}

STATE_DEF_ENTER(EnableSsl) {
    sslMenu = MEM_ALLOC(sizeof(*sslMenu));
    ui_menu_create(sslMenu, disp()->screen, phraseGetDef(PHRASE_SSL));
    sslMenu->onlyCheckable = true;
    ui_menu_addItem(sslMenu, phraseGetDef(PHRASE_ENABLE), LV_TEXT_ALIGN_RIGHT,
                    success, changeSSLstatuse, NULL);
    ui_menu_addItem(sslMenu, phraseGetDef(PHRASE_DISABLE), LV_TEXT_ALIGN_RIGHT,
                    success, changeSSLstatuse, NULL);
    menuMgr()->run(sslMenu, state->parent, &menuCfgBack2idleOBM);
    ui_menu_set_checked(sslMenu, !settings()->server.sslEn);
}

STATE_DEF_ENTER(Success) {
    if (serverItem == SERV_SET_MAIN) {
        snprintf(settings()->server.mainServerIp,
                 sizeof(settings()->server.mainServerIp), "%s", ip);
        uint16_t mserverPort, mservernii;
        STRING_TO_U16(port, &mserverPort);
        STRING_TO_U16(nii, &mservernii);
        settings()->server.mainServerNii  = mservernii;
        settings()->server.mainServerPort = mserverPort;
    } else if (serverItem == SERV_SET_TMS) {
        snprintf(settings()->server.tmsIp, sizeof(settings()->server.tmsIp),
                 "%s", ip);
        uint16_t tmsPort;
        STRING_TO_U16(port, &tmsPort);
        settings()->server.tmsPort = tmsPort;
    }
    settings()->save();
    infoMgrsetCommon(state->parent, state->parent);
    infoMgr()->run(INFO_SUCCESS, &infoFinishCtx, phraseGetDef(PHRASE_SUC_DONME),
                   "");
}
static void setItemToMainServer(int idx, void* userData) {
    VAR_UNUSED(idx);
    VAR_UNUSED(userData);
    serverItem = SERV_SET_MAIN;
}

static void setItemToTms(int idx, void* userData) {
    VAR_UNUSED(idx);
    VAR_UNUSED(userData);
    serverItem = SERV_SET_TMS;
}

STATE_DEF_ENTER(NetworkSettings) {
    serverSetMenu = MEM_ALLOC(sizeof(*serverSetMenu));
    ui_menu_create(serverSetMenu, disp()->screen,
                   phraseGetDef(PHRASE_NET_SPECS));
    ui_menu_addItem(serverSetMenu, phraseGetDef(PHRASE_SERVER_SETTINGS),
                    LV_TEXT_ALIGN_RIGHT, enterIp, setItemToMainServer, NULL);
    ui_menu_addItem(serverSetMenu, phraseGetDef(PHRASE_TMS_SETTINGS),
                    LV_TEXT_ALIGN_RIGHT, enterIp, setItemToTms, NULL);
    ui_menu_addItem(serverSetMenu, phraseGetDef(PHRASE_SSL),
                    LV_TEXT_ALIGN_RIGHT, enableSsl, NULL, NULL);
    menuMgr()->run(serverSetMenu, state->parent, &menuCfgBack2idleOBM);
}

OOP_CTOR(NetworkSettings, State* parent, const char* name) {
    OOP_CALL_CTOR(State, self, parent, name);
    self->base.vtable.enter = STATE_ENTER(NetworkSettings);

    enterIp = (SubState*)MEM_ALLOC(sizeof(SubState));
    OOP_CALL_CTOR(State, enterIp, self, "enter ip");
    enterIp->vtable.enter = STATE_ENTER(EnterIp);

    enterPort = (SubState*)MEM_ALLOC(sizeof(SubState));
    OOP_CALL_CTOR(State, enterPort, self, "enter port");
    enterPort->vtable.enter = STATE_ENTER(EnterPort);

    enableSsl = (SubState*)MEM_ALLOC(sizeof(SubState));
    OOP_CALL_CTOR(State, enableSsl, self, "enable ssl");
    enableSsl->vtable.enter = STATE_ENTER(EnableSsl);

    enterServerId = (SubState*)MEM_ALLOC(sizeof(SubState));
    OOP_CALL_CTOR(State, enterServerId, self, "enter server id");
    enterServerId->vtable.enter = STATE_ENTER(EnterServerId);

    success = (SubState*)MEM_ALLOC(sizeof(SubState));
    OOP_CALL_CTOR(State, success, self, "sucess server settings");
    success->vtable.enter = STATE_ENTER(Success);
}

/******************** Merchant pass reset sub state **********************/

STATE_DEF_ENTER(MerchantPassReset) {
    snprintf(settings()->terminal.merchantPin, LEN_MERCHANT_PIN + 1, "%s",
             MERCHANT_DEFAULT_PIN);
    settings()->save();
    infoMgrsetCommon(state->parent, state->parent);
    infoMgr()->run(INFO_SUCCESS, &infoFinishCtx, phraseGetDef(PHRASE_SUC_DONME),
                   "");
}

OOP_CTOR(MerchantPassReset, State* parent, const char* name) {
    OOP_CALL_CTOR(State, self, parent, name);
    self->base.vtable.enter = STATE_ENTER(MerchantPassReset);
}

/******************** FARA sub state **********************/

STATE_DEF_ENTER(FARA) {
    infoMgrsetCommon(state->parent, state->parent);
    infoMgr()->runDevInfo(&infoFinishCtx);
}

OOP_CTOR(FARA, State* parent, const char* name) {
    OOP_CALL_CTOR(State, self, parent, name);
    self->base.vtable.enter = STATE_ENTER(FARA);
}

/******************** Default Settings sub state **********************/

STATE_DEF_ENTER(DefaultSettings) {
    settings()->reset();
    infoMgrsetCommon(state->parent, state->parent);
    infoMgr()->run(INFO_SUCCESS, &infoFinishCtx, phraseGetDef(PHRASE_SUC_DONME),
                   "");
}

OOP_CTOR(DefaultSettings, State* parent, const char* name) {
    OOP_CALL_CTOR(State, self, parent, name);
    self->base.vtable.enter = STATE_ENTER(DefaultSettings);
}

/******************** Supervisor menu sub state **********************/

static Menu* menu;

STATE_DEF_ENTER(SupervisorMenu) {
    menu = MEM_ALLOC(sizeof(*menu));
    ui_menu_create(menu, disp()->screen, phraseGetDef(PHRASE_SUPERVISOR));
    for (uint8_t i = 0; i < SUBS_ALL; i++) {
        ui_menu_addItem(menu, phraseGetDef(itemTxt[i]), LV_TEXT_ALIGN_RIGHT,
                        subStates[i], NULL, NULL);
    }
    menuMgr()->run(menu, getState(STATE_ID_SUPPORTER), &menuCfgBack2idleOBM);
}

static void SupervisorMenu(State* parent) {
    supervisorMenu = (SubState*)MEM_ALLOC(sizeof(SubState));
    OOP_CALL_CTOR(State, supervisorMenu, parent, "supervisor menu");
    supervisorMenu->vtable.enter = STATE_ENTER(SupervisorMenu);
}

/******************************************************************/

STATE_DEF_ENTER(Supervisor) { SM_GOTO(enterPass); }

OOP_CTOR(Supervisor, State* parent, const char* name) {
    OOP_CALL_CTOR(State, self, parent, name);
    self->base.vtable.enter = STATE_ENTER(Supervisor);

    EnterPassword(self);
    SupervisorMenu(self);
    ChangeMerPin(self);

    subStates[SUBS_NET_SETTINGS] =
        (NetworkSettings*)MEM_ALLOC(sizeof(NetworkSettings));
    OOP_CALL_CTOR(NetworkSettings, subStates[SUBS_NET_SETTINGS], supervisorMenu,
                  "terminal settings");
    subStates[SUBS_KEY_INJECTION] =
        (KeyInjection*)MEM_ALLOC(sizeof(KeyInjection));
    OOP_CALL_CTOR(KeyInjection, subStates[SUBS_KEY_INJECTION], supervisorMenu,
                  "key injection");
    subStates[SUBS_CONFIGURATION] =
        (Configuration*)MEM_ALLOC(sizeof(Configuration));
    OOP_CALL_CTOR(Configuration, subStates[SUBS_CONFIGURATION], supervisorMenu,
                  "configuration");
    subStates[SUBS_FARA] = (FARA*)MEM_ALLOC(sizeof(FARA));
    OOP_CALL_CTOR(FARA, subStates[SUBS_FARA], supervisorMenu, "FARA");
    subStates[SUBS_MERCHANT_PASS_RESET] =
        (MerchantPassReset*)MEM_ALLOC(sizeof(MerchantPassReset));
    OOP_CALL_CTOR(MerchantPassReset, subStates[SUBS_MERCHANT_PASS_RESET],
                  supervisorMenu, "merchant pass reset");
    subStates[SUBS_UPDATE_APP] = (Upgrade*)MEM_ALLOC(sizeof(Upgrade));
    OOP_CALL_CTOR(Upgrade, subStates[SUBS_UPDATE_APP], supervisorMenu,
                  "update app");
    subStates[SUBS_DEFAULT_SETTINGS] =
        (DefaultSettings*)MEM_ALLOC(sizeof(DefaultSettings));
    OOP_CALL_CTOR(DefaultSettings, subStates[SUBS_DEFAULT_SETTINGS],
                  supervisorMenu, "default settings");

    self->substate.networkSettings   = subStates[SUBS_NET_SETTINGS];
    self->substate.KeyInjection      = subStates[SUBS_KEY_INJECTION];
    self->substate.configuration     = subStates[SUBS_CONFIGURATION];
    self->substate.FARA              = subStates[SUBS_FARA];
    self->substate.merchantPassReset = subStates[SUBS_MERCHANT_PASS_RESET];
    self->substate.updateApp         = subStates[SUBS_UPDATE_APP];
    self->substate.DefaultSettings   = subStates[SUBS_DEFAULT_SETTINGS];
}