#include "merchant.h"
#include "states/states.h"
#include "display.h"
#include "eventAll.h"
#include "ui/menu.h"
#include "sys/sys.h"
#include "storage/storage.h"
#include "utility/utility.h"
#include "settings/settings.h"
#include "record/shiftRecs.h"
#include "logger.h"
#include "phrases/phrases.h"
#include "ui/infoPage.h"
#include "inputMgr/inputMgr.h"
#include "menuMgr/menuMgr.h"
#include "infoMgr/infoMgr.h"

static TerminalSettings* terminalStg;

typedef enum {
    SHIFT_ITEM_ENABLE = 0,
    SHIFT_ITEM_SHOW_CURRENT,
    SHIFT_ITEM_CREATE,
    SHIFT_ITEM_CLOSE,
    SHIFT_ITEM_REPORT,
    SHIFT_ITEM_ALL
} ReportsItem_t;

static const Phrases_t shiftItemTxt[SHIFT_ITEM_ALL] = {
    PHRASE_SHIFT_ENABLING, PHRASE_SHIFT_SHOW_CUR, PHRASE_SHIFT_CREATE,
    PHRASE_SHIFT_CLOSE, PHRASE_SHIFT_REPORT};

void onShift();

/******************** En/Dis shift sub state **********************/

static void infoBackToMainCb(InfoResult result, void* userData) {
    VAR_UNUSED(result);
    VAR_UNUSED(userData);
    onShift();
}

static void shifeEnableCb(uint16_t idx, void* userData) {
    if (idx == 1) {
        if (terminalStg->shiftActive) {
            infoMgr()->run(INFO_WARNING,
                           &(InfoFinishCtx){.done = infoBackToMainCb},
                           phraseGetDef(PHRASE_SHIFT_IS_ACTIVE),
                           phraseGetDef(PHRASE_SHIFT_CLOSE_FIRST));
            return;
        }
        // ui_menu_set_checked(EnMenu, EnMenu->idx);
    }
    terminalStg->shiftEnable = !idx;
    Phrases_t phrase = idx ? PHRASE_DEACTIVATE_SUC : PHRASE_ACTIVATE_SUC;
    infoMgr()->run(INFO_SUCCESS, &(InfoFinishCtx){.done = infoBackToMainCb},
                   phraseGetDef(phrase), "");
}

static void enableShift() {
    Menu* EnMenu = MEM_ALLOC(sizeof(*EnMenu));
    ui_menu_create(EnMenu, disp()->screen, phraseGetDef(PHRASE_SHIFT_ENABLING));
    ui_menu_addItem(EnMenu, phraseGetDef(PHRASE_ENABLE), LV_TEXT_ALIGN_RIGHT,
                    NULL, shifeEnableCb, NULL);
    ui_menu_addItem(EnMenu, phraseGetDef(PHRASE_DISABLE), LV_TEXT_ALIGN_RIGHT,
                    NULL, shifeEnableCb, NULL);
    ui_menu_set_checked(EnMenu, !terminalStg->shiftEnable);
    menuMgr()->run(EnMenu, NULL,
                   &(MenuMgrCfg){
                       .timeout   = BACK_IDLE_TMO,
                       .onTimeOut = back2idle,
                       .onExit    = onShift,
                       .userData  = NULL,
                       .ownsMenu  = true,
                   });
}

/******************** Show current shift sub state **********************/

static void showCurrentShift() {
    if (terminalStg->shiftActive) {
        uint32_t  idx = shifts()->getLatestIdx();
        ShiftData data;
        if (shifts()->getKeeped(&data) != 0) {
            return;
        }

        uint32_t sdate  = data.startDate;
        uint32_t stime  = data.startTime;
        char     dt[24] = {0};
        dateTimeToStr(sdate, stime, dt, sizeof(dt));
        infoMgr()->runShift(
            &(InfoFinishCtx){.done = infoBackToMainCb},
            (ShiftInfoCtx_t){.shiftIdx       = idx,
                             .startDate      = dt,
                             .endDate        = "...",
                             .startDateAlign = LV_TEXT_ALIGN_LEFT,
                             .endDateAlign   = LV_TEXT_ALIGN_CENTER});
    } else {
        infoMgr()->run(INFO_WARNING, &(InfoFinishCtx){.done = infoBackToMainCb},
                       phraseGetDef(PHRASE_SHIFT_NO_ACTIVE), "");
    }
}

/******************** Create shift sub state **********************/

static uint32_t sdate, stime;

static void shiftCreateDone(InfoResult res, void* arg) {

    if (res == INFO_RES_FINISH) {
        infoMgr()->run(INFO_SUCCESS, &(InfoFinishCtx){.done = infoBackToMainCb},
                       phraseGetDef(PHRASE_SHIFT_IS_ACTIVATED), "");
        terminalStg->shiftActive = true;
        ShiftData data;
        data.startDate = sdate;
        data.startTime = stime;
        shifts()->keep(&data);
        settings()->save();
    } else {
        onShift();
    }
}

static void createShift() {
    if (!terminalStg->shiftEnable) {
        infoMgr()->run(INFO_WARNING, &(InfoFinishCtx){.done = infoBackToMainCb},
                       phraseGetDef(PHRASE_SHIFT_IS_DEACTIVE),
                       phraseGetDef(PHRASE_SHIFT_EN_FIRST));
        return;
    }
    if (!terminalStg->shiftActive) {
        uint16_t idx = shifts()->getLatestIdx();
        char     sdt[24];
        getDateTimeUint(&sdate, &stime);
        dateTimeToStr(sdate, stime, sdt, sizeof(sdt));
        infoMgr()->runShift(
            &(InfoFinishCtx){.done = shiftCreateDone},
            (ShiftInfoCtx_t){.shiftIdx       = idx,
                             .startDate      = sdt,
                             .endDate        = "...",
                             .startDateAlign = LV_TEXT_ALIGN_LEFT,
                             .endDateAlign   = LV_TEXT_ALIGN_CENTER});
    } else {
        infoMgr()->run(INFO_WARNING, &(InfoFinishCtx){.done = infoBackToMainCb},
                       phraseGetDef(PHRASE_SHIFT_IS_RUNNING), "");
    }
}

/******************** Close shift sub state **********************/

static uint32_t edate, etime;

static void shiftCloseDone(InfoResult res, void* arg) {
    if (res == INFO_RES_FINISH) {
        ShiftData data;
        shifts()->getKeeped(&data);
        data.endDate             = edate;
        data.endTime             = etime;
        terminalStg->shiftActive = false;
        if (shifts()->insert(&data) == 0) {
            infoMgr()->run(INFO_SUCCESS,
                           &(InfoFinishCtx){.done = infoBackToMainCb},
                           phraseGetDef(PHRASE_SHIFT_IS_CLOSED), "");
        } else {
            infoMgr()->run(INFO_ERROR,
                           &(InfoFinishCtx){.done = infoBackToMainCb},
                           phraseGetDef(PHRASE_SHIFT_CLOSE_ERR), "");
        }
    } else {
        onShift();
    }
}

static void closeShift() {
    if (terminalStg->shiftActive) {
        uint16_t  idx = shifts()->getLatestIdx();
        ShiftData data;
        shifts()->getKeeped(&data);
        getDateTimeUint(&edate, &etime);
        char sdt[24] = {0};
        char edt[24] = {0};
        dateTimeToStr(data.startDate, data.startTime, sdt, sizeof(sdt));
        dateTimeToStr(edate, etime, edt, sizeof(edt));
        infoMgr()->runShift(
            &(InfoFinishCtx){.done = shiftCloseDone},
            (ShiftInfoCtx_t){.shiftIdx       = idx,
                             .startDate      = sdt,
                             .endDate        = edt,
                             .startDateAlign = LV_TEXT_ALIGN_LEFT,
                             .endDateAlign   = LV_TEXT_ALIGN_LEFT});
    } else {
        infoMgr()->run(INFO_WARNING, &(InfoFinishCtx){.done = infoBackToMainCb},
                       phraseGetDef(PHRASE_SHIFT_NO_ACTIVE), "");
    }
}

/******************** Shift report sub state **********************/

static void handleReports() {
    uint16_t shiftNum;
    STRING_TO_U16(inmgr()->input, &shiftNum);
    LOG_DEBUG("shiftNum = %d", shiftNum);
    ShiftData data;
    if (shifts()->get(shiftNum, &data) != 0) {
        infoMgr()->run(INFO_WARNING, &(InfoFinishCtx){.done = infoBackToMainCb},
                       phraseGetDef(PHRASE_SHIFT_TARGET_NOT_FND), "");
        return;
    }
    char sdt[24] = {0};
    char edt[24] = {0};
    dateTimeToStr(data.startDate, data.startTime, sdt, sizeof(sdt));
    dateTimeToStr(data.endDate, data.endTime, edt, sizeof(edt));
    infoMgr()->runShift(&(InfoFinishCtx){.done = infoBackToMainCb},
                        (ShiftInfoCtx_t){.shiftIdx       = shiftNum - 1,
                                         .startDate      = sdt,
                                         .endDate        = edt,
                                         .startDateAlign = LV_TEXT_ALIGN_LEFT,
                                         .endDateAlign   = LV_TEXT_ALIGN_LEFT});
}

static void reportInputDone(InputResult result, void* operationContext) {
    if (result == INPUT_RES_FINISHED) {
        handleReports();
    } else {
        onShift();
    }
}

static void shiftReport() {
    inmgr()->run(
        &(InputCfg){.type           = INPUT_TYPE_KEYPAD,
                    .mode           = INMD_ENTER_NUMBERS,
                    .title          = phraseGetDef(PHRASE_SHIFT_SELECT),
                    .info           = "",
                    .maxLen         = LEN_MAX_SHIFT_NUM,
                    .timeout        = BACK_IDLE_TMO,
                    .tocb           = back2idle,
                    .statusBarTitle = phraseGetDef(PHRASE_SHIFT_SELECT)},
        reportInputDone, NULL);
}

/******************** Shift settings state **********************/

static void mainMenuCb(uint16_t idx, void* userData) {
    (void)userData;
    switch (idx) {
    case SHIFT_ITEM_ENABLE:
        enableShift();
        break;
    case SHIFT_ITEM_SHOW_CURRENT:
        showCurrentShift();
        break;
    case SHIFT_ITEM_CREATE:
        createShift();
        break;
    case SHIFT_ITEM_CLOSE:
        closeShift();
        break;
    case SHIFT_ITEM_REPORT:
        shiftReport();
        break;

    default:
        break;
    }
}

static void createUi(Menu* shiftItemMenu) {
    ui_menu_create(shiftItemMenu, disp()->screen, phraseGetDef(PHRASE_SHIFT));
    for (uint8_t i = 0; i < SHIFT_ITEM_ALL; i++) {
        ui_menu_addItem(shiftItemMenu, phraseGetDef(shiftItemTxt[i]),
                        LV_TEXT_ALIGN_RIGHT, NULL, mainMenuCb, NULL);
    }
}

static void onShiftExit(void* arg) {
    VAR_UNUSED(arg);
    settings()->save();
    onMerchant();
}

void onShift() {
    terminalStg         = &settings()->terminal;
    Menu* shiftItemMenu = MEM_ALLOC(sizeof(*shiftItemMenu));
    if (!shiftItemMenu) {
        onMerchant();
        return;
    }
    createUi(shiftItemMenu);
    menuMgr()->run(shiftItemMenu, NULL,
                   &(MenuMgrCfg){
                       .timeout   = BACK_IDLE_TMO,
                       .onTimeOut = back2idle,
                       .onExit    = onShiftExit,
                       .userData  = NULL,
                       .ownsMenu  = true,
                   });
}