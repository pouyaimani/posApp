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

static Menu*     shiftItemMenu;
static lv_obj_t* shiftMenu;

static TerminalSettings* terminalStg;

typedef enum {
    SHIFT_ITEM_ENABLE = 0,
    SHIFT_ITEM_SHOW_CURRENT,
    SHIFT_ITEM_CREATE,
    SHIFT_ITEM_CLOSE,
    SHIFT_ITEM_REPORT,
    SHIFT_ITEM_ALL
} ReportsItem_t;

static SubState* subShift[SHIFT_ITEM_ALL];

static const Phrases_t shiftItemTxt[SHIFT_ITEM_ALL] = {
    PHRASE_SHIFT_ENABLING, PHRASE_SHIFT_SHOW_CUR, PHRASE_SHIFT_CREATE,
    PHRASE_SHIFT_CLOSE, PHRASE_SHIFT_REPORT};

static Menu* EnMenu;

static void ShiftMenuAdd(lv_obj_t* menu, const char* description,
                         const char* val, lv_text_align_t txtAlign) {

    // Create container
    lv_obj_t* cont = lv_obj_create(menu);
    LV_SET_SIZE(cont, lv_pct(100), lv_pct(33));

    // Remove default styling if needed
    LV_SET_PAD_ALL(cont, 3);

    // Enable horizontal flex layout
    lv_obj_set_flex_flow(cont, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(cont,
                          LV_FLEX_ALIGN_SPACE_BETWEEN, // main axis
                          LV_FLEX_ALIGN_CENTER,        // cross axis
                          LV_FLEX_ALIGN_CENTER);       // track cross

    // Description label (right side)
    lv_obj_t* desc = lv_label_create(cont);
    LV_SET_SIZE(desc, lv_pct(50), LV_SIZE_CONTENT);
    LV_SET_TEXT_FONT(desc, FONT_16);
    LV_SET_TEXT_ALIGN(desc, LV_TEXT_ALIGN_RIGHT);
    lv_label_set_long_mode(desc, LV_LABEL_LONG_SCROLL);
    LV_SET_TEXT(desc, description);

    // Value label (left side)
    lv_obj_t* value = lv_label_create(cont);
    LV_SET_SIZE(value, lv_pct(50), LV_SIZE_CONTENT);
    LV_SET_TEXT_FONT(value, FONT_16);
    LV_SET_TEXT_ALIGN(value, txtAlign);
    lv_label_set_long_mode(value, LV_LABEL_LONG_SCROLL);
    lv_obj_set_style_base_dir(value, LV_BASE_DIR_LTR, 0);

    LV_SET_TEXT(value, val);
}

lv_obj_t* createShiftMenu(lv_obj_t* parent) {
    lv_obj_t* main = lv_obj_create(parent);
    LV_SET_SIZE(main, lv_pct(90), lv_pct(70));
    LV_ALIGN(main, LV_ALIGN_CENTER, 0, 0);
    LV_SET_BORDER_WIDTH(main, 5);
    LV_SET_BORDER_COLOR(main, UI_COLOR_PRIMARY);
    LV_SET_RADIUS(main, 8);
    LV_SET_BORDER_OPA(main, LV_OPA_COVER);

    /* Vertical layout */
    LV_SET_FLEX_FLOW(main, LV_FLEX_FLOW_COLUMN);
    LV_SET_FLEX_ALIGN(main, LV_FLEX_ALIGN_START, /* main axis */
                      LV_FLEX_ALIGN_START,       /* cross axis */
                      LV_FLEX_ALIGN_START);      /* track align */
    lv_obj_set_style_base_dir(main, LV_BASE_DIR_RTL, 0);
    return main;
}

static void showShift(lv_obj_t* menu, int latest, const char* sdt,
                      const char* edt, lv_text_align_t sAlign,
                      lv_text_align_t eAlign) {
    char strNum[6];
    intToStr(latest + 1, strNum, 6);
    ShiftMenuAdd(menu, phraseGetDef(PHRASE_ASHIFT_NUM), strNum,
                 LV_TEXT_ALIGN_CENTER);
    DEFINE_STRING(dsc, 36);
    snprintf(dsc, sizeof(dsc), "%s  ", phraseGetDef(PHRASE_BEG_DT));
    ShiftMenuAdd(menu, dsc, sdt, sAlign);
    memset(dsc, 0, sizeof(dsc));
    snprintf(dsc, sizeof(dsc), "%s  ", phraseGetDef(PHRASE_FIN_DT));
    ShiftMenuAdd(menu, dsc, edt, eAlign);
}

/******************** En/Dis shift sub state **********************/

STATE_DEF_ENTER(ShiftEnable) {
    ui_menu_on_off(EnMenu, disp()->screen, NULL, NULL,
                   phraseGetDef(PHRASE_SHIFT_ENABLING));
    ui_menu_set_checked(EnMenu, !terminalStg->shiftEnable);
    ui_menu_show(EnMenu);
}

STATE_DEF_EXIT(ShiftEnable) {
    ui_menu_hide(EnMenu);
    ui_menu_destroy(EnMenu);
    settings()->save();
}

STATE_DEF_HANDLE(ShiftEnable, KeypadEvent) {
    ui_menu_handleItem(EnMenu, ev->key);
    if (ev->key == KEY_ESC) {
        SM_GOTO(state->parent);
    } else if (ev->key == KEY_ENTER) {
        if (EnMenu->idx) {
            if (terminalStg->shiftActive) {
                infoMgrsetCommon(state->parent, state->parent);
                infoMgr()->run(INFO_WARNING, &infoFinishCtx,
                               phraseGetDef(PHRASE_SHIFT_IS_ACTIVE),
                               phraseGetDef(PHRASE_SHIFT_CLOSE_FIRST));
                return;
            }
        }
        ui_menu_set_checked(EnMenu, EnMenu->idx);
        terminalStg->shiftEnable = !EnMenu->idx;
    }
}

/******************** Show current shift sub state **********************/

STATE_DEF_ENTER(ShowCurrentShift) {
    if (terminalStg->shiftActive) {
        uint32_t  idx = shifts()->getLatestIdx();
        ShiftData data;
        if (shifts()->getKeeped(&data) != 0) {
            return;
        }

        uint32_t sdate  = data.startDate;
        uint32_t stime  = data.startTime;
        char     dt[24] = {0};
        shiftMenu       = createShiftMenu(disp()->screen);
        dateTimeToStr(sdate, stime, dt, sizeof(dt));
        showShift(shiftMenu, idx, dt, "...", LV_TEXT_ALIGN_LEFT,
                  LV_TEXT_ALIGN_CENTER);
        LV_SHOW(shiftMenu);
    } else {
        infoMgrsetCommon(state->parent, state->parent);
        infoMgr()->run(INFO_WARNING, &infoFinishCtx,
                       phraseGetDef(PHRASE_SHIFT_NO_ACTIVE), "");
    }
}

STATE_DEF_EXIT(ShowCurrentShift) {
    if (lv_obj_is_valid(shiftMenu)) {
        LV_HIDE(shiftMenu);
        LV_DELETE(shiftMenu);
    }
}

STATE_DEF_HANDLE(ShowCurrentShift, KeypadEvent) {
    if (ev->key == KEY_ESC) {
        SM_GOTO(state->parent);
    }
}

/******************** Create shift sub state **********************/

static uint32_t sdate, stime;

STATE_DEF_ENTER(CreateShift) {
    if (!terminalStg->shiftEnable) {
        infoMgrsetCommon(state->parent, state->parent);
        infoMgr()->run(INFO_WARNING, &infoFinishCtx,
                       phraseGetDef(PHRASE_SHIFT_IS_DEACTIVE),
                       phraseGetDef(PHRASE_SHIFT_EN_FIRST));
        return;
    }
    if (!terminalStg->shiftActive) {
        uint16_t idx = shifts()->getLatestIdx();
        shiftMenu    = createShiftMenu(disp()->screen);
        char sdt[24];
        getDateTimeUint(&sdate, &stime);
        dateTimeToStr(sdate, stime, sdt, sizeof(sdt));
        showShift(shiftMenu, idx, sdt, "...", LV_TEXT_ALIGN_LEFT,
                  LV_TEXT_ALIGN_CENTER);
        LV_SHOW(shiftMenu);
    } else {
        infoMgrsetCommon(state->parent, state->parent);
        infoMgr()->run(INFO_WARNING, &infoFinishCtx,
                       phraseGetDef(PHRASE_SHIFT_IS_RUNNING), "");
    }
}

STATE_DEF_EXIT(CreateShift) {
    if (lv_obj_is_valid(shiftMenu)) {
        LV_HIDE(shiftMenu);
        LV_DELETE(shiftMenu);
    }
}

STATE_DEF_HANDLE(CreateShift, KeypadEvent) {
    if (ev->key == KEY_ESC) {
        SM_GOTO(state->parent);
    } else {
        infoMgrsetCommon(state->parent, state->parent);
        infoMgr()->run(INFO_SUCCESS, &infoFinishCtx,
                       phraseGetDef(PHRASE_SHIFT_IS_ACTIVATED), "");
        terminalStg->shiftActive = true;
        ShiftData data;
        data.startDate = sdate;
        data.startTime = stime;
        shifts()->keep(&data);
        settings()->save();
    }
}

/******************** Close shift sub state **********************/

static uint32_t edate, etime;

STATE_DEF_ENTER(CloseShift) {
    if (terminalStg->shiftActive) {
        uint16_t  idx = shifts()->getLatestIdx();
        ShiftData data;
        shifts()->getKeeped(&data);
        getDateTimeUint(&edate, &etime);
        char sdt[24] = {0};
        char edt[24] = {0};
        shiftMenu    = createShiftMenu(disp()->screen);
        dateTimeToStr(data.startDate, data.startTime, sdt, sizeof(sdt));
        dateTimeToStr(edate, etime, edt, sizeof(edt));
        showShift(shiftMenu, idx, sdt, edt, LV_TEXT_ALIGN_LEFT,
                  LV_TEXT_ALIGN_LEFT);
        LV_SHOW(shiftMenu);
    } else {
        infoMgrsetCommon(state->parent, state->parent);
        infoMgr()->run(INFO_WARNING, &infoFinishCtx,
                       phraseGetDef(PHRASE_SHIFT_NO_ACTIVE), "");
    }
}

STATE_DEF_EXIT(CloseShift) {
    if (lv_obj_is_valid(shiftMenu)) {
        LV_HIDE(shiftMenu);
        LV_DELETE(shiftMenu);
    }
}

STATE_DEF_HANDLE(CloseShift, KeypadEvent) {
    if (ev->key == KEY_ESC) {
        SM_GOTO(state->parent);
    } else {
        ShiftData data;
        shifts()->getKeeped(&data);
        data.endDate             = edate;
        data.endTime             = etime;
        terminalStg->shiftActive = false;
        if (shifts()->insert(&data) == 0) {
            infoMgrsetCommon(state->parent, state->parent);
            infoMgr()->run(INFO_SUCCESS, &infoFinishCtx,
                           phraseGetDef(PHRASE_SHIFT_IS_CLOSED), "");
        } else {
            infoMgrsetCommon(state->parent, state->parent);
            infoMgr()->run(INFO_ERROR, &infoFinishCtx,
                           phraseGetDef(PHRASE_SHIFT_CLOSE_ERR), "");
        }
    }
}

/******************** Shift report sub state **********************/

static SubState* handleReports;

STATE_DEF_ENTER(HandleReports) {
    uint16_t shiftNum;
    STRING_TO_U16(inmgr()->input, &shiftNum);
    LOG_DEBUG("shiftNum = %d", shiftNum);
    ShiftData data;
    if (shifts()->get(shiftNum, &data) != 0) {
        infoMgrsetCommon(state->parent, state->parent);
        infoMgr()->run(INFO_WARNING, &infoFinishCtx,
                       phraseGetDef(PHRASE_SHIFT_TARGET_NOT_FND), "");
        return;
    }
    char sdt[24] = {0};
    char edt[24] = {0};
    shiftMenu    = createShiftMenu(disp()->screen);
    dateTimeToStr(data.startDate, data.startTime, sdt, sizeof(sdt));
    dateTimeToStr(data.endDate, data.endTime, edt, sizeof(edt));
    showShift(shiftMenu, shiftNum - 1, sdt, edt, LV_TEXT_ALIGN_LEFT,
              LV_TEXT_ALIGN_LEFT);
    LV_SHOW(shiftMenu);
}

STATE_DEF_EXIT(HandleReports) {
    if (lv_obj_is_valid(shiftMenu)) {
        LV_HIDE(shiftMenu);
        LV_DELETE(shiftMenu);
    }
}

STATE_DEF_HANDLE(HandleReports, KeypadEvent) {
    if (ev->key == KEY_ESC || ev->key == KEY_ENTER) {
        SM_GOTO(state->parent);
    }
}

STATE_DEF_ENTER(ShiftReports) {
    memset(&inFinishCtx, 0, sizeof(InputFinishCtx));
    inFinishCtx.onFinish = handleReports;
    inFinishCtx.onCancel = state->parent;
    inmgr()->run(
        &(InputCfg){.type           = INPUT_TYPE_KEYPAD,
                    .mode           = INMD_ENTER_NUMBERS,
                    .title          = phraseGetDef(PHRASE_SHIFT_SELECT),
                    .info           = "",
                    .maxLen         = LEN_MAX_SHIFT_NUM,
                    .timeout        = BACK_IDLE_TMO,
                    .tocb           = back2idle,
                    .statusBarTitle = phraseGetDef(PHRASE_SHIFT_SELECT)},
        inputComplete, &inFinishCtx);
    // GOTO_INPUT(state->parent, handleReports,
    // phraseGetDef(PHRASE_SHIFT_SELECT),
    //            "", 3, IN_MODE_NUMBERS, NULL);
}

/******************** Shift settings state **********************/

static void createUi() {
    ui_menu_create(shiftItemMenu, disp()->screen, phraseGetDef(PHRASE_SHIFT));
    for (uint8_t i = 0; i < SHIFT_ITEM_ALL; i++) {
        ui_menu_addItem(shiftItemMenu, phraseGetDef(shiftItemTxt[i]),
                        LV_TEXT_ALIGN_RIGHT, subShift[i], NULL, NULL);
    }
}

STATE_DEF_ENTER(Shift) {
    createUi();
    menuMgr()->run(shiftItemMenu, state->parent, &menuCfgBack2idleOBC);
}

OOP_CTOR(Shift, State* parent, const char* name) {
    OOP_CALL_CTOR(State, self, parent, name);
    self->base.vtable.enter = STATE_ENTER(Shift);
    terminalStg             = &settings()->terminal;

    subShift[SHIFT_ITEM_ENABLE] = (SubState*)MEM_ALLOC(sizeof(SubState));
    OOP_CALL_CTOR(State, subShift[SHIFT_ITEM_ENABLE], self, "en/dis shift");
    subShift[SHIFT_ITEM_ENABLE]->vtable.enter = STATE_ENTER(ShiftEnable);
    subShift[SHIFT_ITEM_ENABLE]->vtable.exit  = STATE_EXIT(ShiftEnable);
    subShift[SHIFT_ITEM_ENABLE]->vtable.handleKeypad =
        STATE_HANDLE(ShiftEnable, KeypadEvent);

    subShift[SHIFT_ITEM_SHOW_CURRENT] = (SubState*)MEM_ALLOC(sizeof(SubState));
    OOP_CALL_CTOR(State, subShift[SHIFT_ITEM_SHOW_CURRENT], self,
                  "show current shift");
    subShift[SHIFT_ITEM_SHOW_CURRENT]->vtable.enter =
        STATE_ENTER(ShowCurrentShift);
    subShift[SHIFT_ITEM_SHOW_CURRENT]->vtable.exit =
        STATE_EXIT(ShowCurrentShift);
    subShift[SHIFT_ITEM_SHOW_CURRENT]->vtable.handleKeypad =
        STATE_HANDLE(ShowCurrentShift, KeypadEvent);

    subShift[SHIFT_ITEM_CREATE] = (SubState*)MEM_ALLOC(sizeof(SubState));
    OOP_CALL_CTOR(State, subShift[SHIFT_ITEM_CREATE], self, "create shift");
    subShift[SHIFT_ITEM_CREATE]->vtable.enter = STATE_ENTER(CreateShift);
    subShift[SHIFT_ITEM_CREATE]->vtable.exit  = STATE_EXIT(CreateShift);
    subShift[SHIFT_ITEM_CREATE]->vtable.handleKeypad =
        STATE_HANDLE(CreateShift, KeypadEvent);

    subShift[SHIFT_ITEM_CLOSE] = (SubState*)MEM_ALLOC(sizeof(SubState));
    OOP_CALL_CTOR(State, subShift[SHIFT_ITEM_CLOSE], self, "close shift");
    subShift[SHIFT_ITEM_CLOSE]->vtable.enter = STATE_ENTER(CloseShift);
    subShift[SHIFT_ITEM_CLOSE]->vtable.exit  = STATE_EXIT(CloseShift);
    subShift[SHIFT_ITEM_CLOSE]->vtable.handleKeypad =
        STATE_HANDLE(CloseShift, KeypadEvent);

    subShift[SHIFT_ITEM_REPORT] = (SubState*)MEM_ALLOC(sizeof(SubState));
    OOP_CALL_CTOR(State, subShift[SHIFT_ITEM_REPORT], self, "Shift reports");
    subShift[SHIFT_ITEM_REPORT]->vtable.enter = STATE_ENTER(ShiftReports);

    handleReports = (SubState*)MEM_ALLOC(sizeof(SubState));
    OOP_CALL_CTOR(State, handleReports, self, "Shift reports");
    handleReports->vtable.enter = STATE_ENTER(HandleReports);
    handleReports->vtable.exit  = STATE_EXIT(HandleReports);
    handleReports->vtable.handleKeypad =
        STATE_HANDLE(HandleReports, KeypadEvent);
    shiftItemMenu = MEM_ALLOC(sizeof(*shiftItemMenu));
    EnMenu        = MEM_ALLOC(sizeof(*EnMenu));
}