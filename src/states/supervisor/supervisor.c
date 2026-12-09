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
#include "supervisorPwd/passwordMgr.h"
#include "ped/ped.h"
#include "txnMgr/txnMgr.h"
#include "txnMgr/txnDef.h"
#include "rki/rkiSession.h"

static enum {
    ITEM_MAIN = 0,
    ITEM_TMS,
    ITEM_SSL,
} selectedItem;

static Menu* menu;

static State*  previousState;
static Upgrade upgradeApp;

static char ip[24];
static char port[5];
static char nii[5];

static void onSupervisorMenu();

void back2supervisor(InfoResult result, void* userData) { onSupervisorMenu(); }

/******************** Server settings sub state **********************/
static void networkSettings();
static void enterPort(CallBackNoArg_t cb);

void saveDone(InfoResult result, void* userData) {
    VAR_UNUSED(result);
    VAR_UNUSED(userData);
    networkSettings();
}

static void saveMainServerInfo(void* userData) {
    snprintf(settings()->server.mainServerIp,
             sizeof(settings()->server.mainServerIp), "%s", ip);
    uint16_t mserverPort, mservernii;
    STRING_TO_U16(port, &mserverPort);
    STRING_TO_U16(nii, &mservernii);
    settings()->server.mainServerNii  = mservernii;
    settings()->server.mainServerPort = mserverPort;
    settings()->save();

    infoMgr()->run(INFO_SUCCESS, &(InfoFinishCtx){.done = saveDone},
                   phraseGetDef(PHRASE_SUC_DONME), "");
}

static void saveTmsServerInfo(int idx, void* userData) {
    VAR_UNUSED(userData);
    snprintf(settings()->server.tmsIp, sizeof(settings()->server.tmsIp), "%s",
             ip);
    uint16_t tmsPort;
    STRING_TO_U16(port, &tmsPort);
    settings()->server.tmsPort = tmsPort;
    settings()->save();
    infoMgr()->run(INFO_SUCCESS, &(InfoFinishCtx){.done = saveDone},
                   phraseGetDef(PHRASE_SUC_DONME), "");
}

void serverIdInputDone(InputResult result, void* userData) {
    CallBackNoArg_t cb = userData;
    if (result == INPUT_RES_FINISHED) {
        if (cb)
            cb();
    } else if (result == INPUT_RES_CANCELED) {
        networkSettings();
    }
}

static void enterServerId(CallBackNoArg_t cb) {
    inmgr()->run(&(InputCfg){.type    = INPUT_TYPE_KEYPAD,
                             .mode    = INMD_ENTER_NUMBERS,
                             .title   = phraseGetDef(PHRASE_ENTER_SERV_ID),
                             .info    = "",
                             .maxLen  = 4,
                             .timeout = BACK_IDLE_TMO,
                             .tocb    = back2idle,
                             .statusBarTitle = phraseGetDef(PHRASE_INP_IP)},
                 serverIdInputDone, cb);
    inmgr()->commit(nii, NULL, sizeof(nii));
    intToStr(settings()->server.mainServerNii, nii, sizeof(nii));
    inmgr()->set(INPUT_TYPE_KEYPAD, nii);
}

void portInputDone(InputResult result, void* userData) {
    CallBackNoArg_t cb = userData;
    if (result == INPUT_RES_FINISHED) {
        if (selectedItem == ITEM_MAIN) {
            enterServerId(userData);
        } else {
            if (cb)
                cb();
        }
    } else if (result == INPUT_RES_CANCELED) {
        networkSettings();
    }
}

static void enterPort(CallBackNoArg_t cb) {
    inmgr()->run(&(InputCfg){.type    = INPUT_TYPE_KEYPAD,
                             .mode    = INMD_ENTER_NUMBERS,
                             .title   = phraseGetDef(PHRASE_ENTER_SERV_PORT),
                             .info    = "",
                             .maxLen  = 4,
                             .timeout = BACK_IDLE_TMO,
                             .tocb    = back2idle,
                             .statusBarTitle = phraseGetDef(PHRASE_INP_IP)},
                 portInputDone, cb);
    inmgr()->commit(port, NULL, sizeof(port));
    intToStr(selectedItem == ITEM_MAIN ? settings()->server.mainServerPort
                                       : settings()->server.tmsPort,
             port, sizeof(port));
    inmgr()->set(INPUT_TYPE_KEYPAD, port);
}

static void changeSSLstatuse(int idx, void* userData) {
    VAR_UNUSED(userData);
    settings()->server.sslEn = !(idx);
}

static void enableSsl() {
    menu = MEM_ALLOC(sizeof(*menu));
    ui_menu_create(menu, disp()->screen, phraseGetDef(PHRASE_SSL));
    menu->onlyCheckable = true;
    ui_menu_addItem(menu, phraseGetDef(PHRASE_ENABLE), LV_TEXT_ALIGN_RIGHT,
                    NULL, changeSSLstatuse, NULL);
    ui_menu_addItem(menu, phraseGetDef(PHRASE_DISABLE), LV_TEXT_ALIGN_RIGHT,
                    NULL, changeSSLstatuse, NULL);
    menuMgr()->run(menu, NULL,
                   &(MenuMgrCfg){
                       .timeout   = BACK_IDLE_TMO,
                       .onTimeOut = back2idle,
                       .onExit    = networkSettings,
                       .userData  = NULL,
                       .ownsMenu  = true,
                   });
    ui_menu_set_checked(menu, !settings()->server.sslEn);
}

void ipInputDone(InputResult result, void* userData) {
    CallBackNoArg_t cb = userData;
    if (result == INPUT_RES_FINISHED) {
        enterPort(cb);
    } else if (result == INPUT_RES_CANCELED) {
        networkSettings();
    }
}

static void enterIp(int idx, void* userData) {
    inmgr()->run(&(InputCfg){.type    = INPUT_TYPE_KEYPAD,
                             .mode    = INMD_ENTER_IP,
                             .title   = phraseGetDef(PHRASE_ENTER_SERV_IP),
                             .info    = "",
                             .maxLen  = LEN_MAX_IP,
                             .timeout = BACK_IDLE_TMO,
                             .tocb    = back2idle,
                             .statusBarTitle = phraseGetDef(PHRASE_INP_IP)},
                 ipInputDone, userData);
    selectedItem = idx;
    inmgr()->set(INPUT_TYPE_KEYPAD, selectedItem == ITEM_MAIN
                                        ? settings()->server.mainServerIp
                                        : settings()->server.tmsIp);
    inmgr()->commit(ip, NULL, sizeof(ip));
}

static void networkSettings() {
    menu = MEM_ALLOC(sizeof(*menu));
    ui_menu_create(menu, disp()->screen, phraseGetDef(PHRASE_NET_SPECS));
    ui_menu_addItem(menu, phraseGetDef(PHRASE_SERVER_SETTINGS),
                    LV_TEXT_ALIGN_RIGHT, NULL, enterIp, saveMainServerInfo);
    ui_menu_addItem(menu, phraseGetDef(PHRASE_TMS_SETTINGS),
                    LV_TEXT_ALIGN_RIGHT, NULL, enterIp, saveTmsServerInfo);
    ui_menu_addItem(menu, phraseGetDef(PHRASE_SSL), LV_TEXT_ALIGN_RIGHT, NULL,
                    enableSsl, NULL);
    menuMgr()->run(menu, NULL,
                   &(MenuMgrCfg){
                       .timeout   = BACK_IDLE_TMO,
                       .onTimeOut = back2idle,
                       .onExit    = onSupervisorMenu,
                       .userData  = NULL,
                       .ownsMenu  = true,
                   });
}

static void onRkiDone(const RkiSessionReport* report) {

    if (!report)
        return;

    if (report->error == RKI_SESSION_ERR_NONE) {
        LOG_DEBUG("RKI completed successfully");

        /* Show success message. */

    } else {
        LOG_ERROR("RKI failed: txn=%d step=%d error=%d code=%d",
                  (int)report->txnType, (int)report->step, (int)report->error,
                  report->code);

        /* Show failure message. */
    }
}

void startRki(void) {
    if (!rkiSessionStart(onRkiDone)) {
        LOG_ERROR("RKI session rejected");
    }
}

int8_t injectOffline() {
    // 8F161C2B5F0E891FD943013BC2D85909
    unsigned char masterKey[16] = {0x8F, 0x16, 0x1C, 0x2B, 0x5F, 0x0E,
                                   0x89, 0x1F, 0xD9, 0x43, 0x01, 0x3B,
                                   0xC2, 0xD8, 0x59, 0x09};
    // FB5AE17356401A273D40FC4693373960
    unsigned char logonMacKey[16] = {0xFB, 0x5A, 0xE1, 0x73, 0x56, 0x40,
                                     0x1A, 0x27, 0x3D, 0x40, 0xFC, 0x46,
                                     0x93, 0x37, 0x39, 0x60};

    PedErr_t err = ped()->injectMasterKey(masterKey, sizeof(masterKey));
    RETURN_VALUE_IF_NOT(err, PED_ERR_OK, ;, ERR_NOK);
    err = ped()->injectMacKey(logonMacKey, sizeof(logonMacKey));
    RETURN_VALUE_IF_NOT(err, PED_ERR_OK, ;, ERR_NOK);
    return ERR_OK;
}

static void injectKeys() {
    int8_t    err = injectOffline();
    Phrases_t id =
        err == ERR_OK ? PHRASE_KEY_INJ_SUCCEED : PHRASE_KEY_INJ_FAILED;
    int8_t infoType = err == ERR_OK ? INFO_SUCCESS : INFO_ERROR;
    infoMgr()->run(infoType, &(InfoFinishCtx){.done = back2supervisor},
                   phraseGetDef(id), "");
}

/******************** Configuration sub state **********************/

static void configuration();

static void transactionDone(InfoResult res, void* arg) {
    TxnFlowStatus* status = (TxnFlowStatus*)arg;
    LOG_TRACE("status->result  = %d , status->code = %d", status->result,
              status->code);
    if (status->result == TXN_FLOW_SUCCESS && status->code == 0) {
        LOG_TRACE("saving settings ...");
        settings()->save();
    }
    configuration();
}

static void onLogon(int idx, void* userData) {
    VAR_UNUSED(idx);
    VAR_UNUSED(userData);
    txnMgr()->run(&logonTxnCfg, transactionDone);
}

static void onConfig(int idx, void* userData) {
    VAR_UNUSED(idx);
    VAR_UNUSED(userData);
    txnMgr()->run(&cfgTxnCfg, transactionDone);
}

static void configuration() {
    menu = (Menu*)MEM_ALLOC(sizeof(Menu));
    ui_menu_create(menu, disp()->screen, phraseGetDef(PHRASE_CONFIGURATION));
    ui_menu_addItem(menu, phraseGetDef(PHRASE_GET_KEY), LV_TEXT_ALIGN_RIGHT,
                    NULL, onLogon, NULL);
    ui_menu_addItem(menu, phraseGetDef(PHRASE_GET_MERCHANT_DATA),
                    LV_TEXT_ALIGN_RIGHT, NULL, onConfig, NULL);
    menuMgr()->run(menu, NULL,
                   &(MenuMgrCfg){
                       .timeout   = BACK_IDLE_TMO,
                       .onTimeOut = back2idle,
                       .onExit    = onSupervisorMenu,
                       .userData  = NULL,
                       .ownsMenu  = true,
                   });
}

/******************** Merchant pass reset sub state **********************/

static void onMerchantPassReset() {
    snprintf(settings()->terminal.merchantPin, LEN_MERCHANT_PIN + 1, "%s",
             MERCHANT_DEFAULT_PIN);
    settings()->save();
    infoMgr()->run(INFO_SUCCESS, &(InfoFinishCtx){.done = back2supervisor},
                   phraseGetDef(PHRASE_SUC_DONME), "");
}

static void onFARA() {}

static void onDefaultSettings() {
    settings()->reset();
    infoMgr()->run(INFO_SUCCESS, &(InfoFinishCtx){.done = back2supervisor},
                   phraseGetDef(PHRASE_SUC_DONME), "");
}

static void onSupervisorMenu() {
    menu = MEM_ALLOC(sizeof(*menu));
    ui_menu_create(menu, disp()->screen, phraseGetDef(PHRASE_SUPERVISOR));

    ui_menu_addItem(menu, phraseGetDef(PHRASE_NETWORK_SETTINGS),
                    LV_TEXT_ALIGN_RIGHT, NULL, networkSettings, NULL);
    ui_menu_addItem(menu, phraseGetDef(PHRASE_KEY_INJECTION),
                    LV_TEXT_ALIGN_RIGHT, NULL, injectKeys, NULL);
    ui_menu_addItem(menu, phraseGetDef(PHRASE_CONFIGURATION),
                    LV_TEXT_ALIGN_RIGHT, NULL, configuration, NULL);
    ui_menu_addItem(menu, phraseGetDef(PHRASE_FARA), LV_TEXT_ALIGN_RIGHT, NULL,
                    onFARA, NULL);
    ui_menu_addItem(menu, phraseGetDef(PHRASE_RESET_MERCHAT_PIN),
                    LV_TEXT_ALIGN_RIGHT, NULL, onMerchantPassReset, NULL);
    ui_menu_addItem(menu, phraseGetDef(PHRASE_UPDATE_APP), LV_TEXT_ALIGN_RIGHT,
                    &upgradeApp, NULL, NULL);
    ui_menu_addItem(menu, phraseGetDef(PHRASE_DEFAULT_SETTINGS),
                    LV_TEXT_ALIGN_RIGHT, NULL, onDefaultSettings, NULL);

    menuMgr()->run(menu, getState(STATE_ID_SUPPORTER), &menuCfgBack2idleOBM);
}

STATE_DEF_ENTER(Supervisor) { onSupervisorMenu(); }

OOP_CTOR(Supervisor, State* parent, const char* name) {
    OOP_CALL_CTOR(State, self, parent, name);
    self->base.vtable.enter = STATE_ENTER(Supervisor);

    previousState = parent;
    OOP_CALL_CTOR(Upgrade, &upgradeApp, self, "");
}