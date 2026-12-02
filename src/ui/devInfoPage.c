#include "devInfoPage.h"
#include "states.h"
#include "logger.h"
#include "mylvgl.h"
#include "display.h"
#include "utility/utility.h"
#include "font/myFont.h"
#include "myColor.h"
#include "phrases/phrases.h"
#include "cellular/cellular.h"
#include "settings/settings.h"
#include "version.h"

static void rowMenuAdd(lv_obj_t* menu, const char* description,
                       lv_base_dir_t rdir, const char* val,
                       lv_base_dir_t ldir) {

    // Create container
    lv_obj_t* cont = lv_obj_create(menu);
    LV_SET_SIZE(cont, lv_pct(100), LV_SIZE_CONTENT);

    // Remove default styling if needed
    LV_SET_PAD_ALL(cont, 0);
    lv_obj_set_style_border_side(cont, LV_BORDER_SIDE_BOTTOM, 0);
    LV_SET_BORDER_WIDTH(cont, 1);

    // Enable horizontal flex layout
    lv_obj_set_flex_flow(cont, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(cont,
                          LV_FLEX_ALIGN_SPACE_BETWEEN, // main axis
                          LV_FLEX_ALIGN_CENTER,        // cross axis
                          LV_FLEX_ALIGN_CENTER);       // track cross

    // Description label (right side)
    lv_obj_t* desc = lv_label_create(cont);
    LV_SET_SIZE(desc, lv_pct(35), LV_SIZE_CONTENT);
    LV_SET_TEXT_FONT(desc, FONT_16);
    LV_SET_TEXT_ALIGN(desc, LV_TEXT_ALIGN_RIGHT);
    lv_label_set_long_mode(desc, LV_LABEL_LONG_SCROLL);
    LV_SET_TEXT(desc, description);
    lv_obj_set_style_base_dir(desc, rdir, LV_PART_MAIN);

    // Value label (left side)
    lv_obj_t* value = lv_label_create(cont);
    LV_SET_SIZE(value, lv_pct(65), LV_SIZE_CONTENT);
    LV_SET_TEXT_FONT(value, FONT_16);
    LV_SET_TEXT_ALIGN(value, LV_TEXT_ALIGN_LEFT);
    lv_label_set_long_mode(value, LV_LABEL_LONG_SCROLL);
    lv_obj_set_style_base_dir(value, ldir, LV_PART_MAIN);

    LV_SET_TEXT(value, val);
}

lv_obj_t* uiRowMenu(lv_obj_t* parent) {
    lv_obj_t* main = lv_obj_create(parent);
    LV_SET_SIZE(main, lv_pct(97), lv_pct(100));
    LV_ALIGN(main, LV_ALIGN_CENTER, 0, 0);
    lv_obj_set_scroll_dir(main, LV_DIR_VER);

    /* Vertical layout */
    LV_SET_FLEX_FLOW(main, LV_FLEX_FLOW_COLUMN);
    LV_SET_FLEX_ALIGN(main, LV_FLEX_ALIGN_START, /* main axis */
                      LV_FLEX_ALIGN_START,       /* cross axis */
                      LV_FLEX_ALIGN_START);      /* track align */

    /* Optional spacing between items */
    LV_SET_ROW_PAD(main, 0);
    lv_obj_set_style_base_dir(main, LV_BASE_DIR_RTL, 0);
    return main;
}

void getSimOpNameImsi(int op, char* out, size_t size) {
    Phrases_t phrase;
    switch (op) {
    case 11:
        phrase = PHRASE_SIM_OP_MCI;
        break;
    case 35:
        phrase = PHRASE_SIM_OP_MTN;
        break;
    case 20:
        phrase = PHRASE_SIM_OP_RIGHTEL;
        break;
    case 8:
        phrase = PHRASE_SIM_OP_SHTL;
        break;
    default:
        phrase = PHRASE_NKN_OPERATOR;
    }
    memset(out, 0, size);
    snprintf(out, size, "%s", phraseGetDef(phrase));
}

static void getOperatorDsc(char* op, size_t size) {
    static char* current = NULL;
    SimCardSlot  slot;

    if (OOP_CALL(cellular(), getActiveSlot, &slot) != CELL_ERR_OK) {
        snprintf(op, size, "%s", phraseGetDef(PHRASE_NO_SIM));
        LOG_TRACE("Simcard status error.");
        return;
    }

    if (OOP_CALL(cellular(), getSimStatus, slot) != SIM_STATUS_OK) {
        snprintf(op, size, "%s", phraseGetDef(PHRASE_NO_SIM));
        LOG_TRACE("Simcard status error.");
        return;
    }

    CellSimInfo simInfo;
    if (OOP_CALL(cellular(), getSimInfo, &simInfo) != CELL_ERR_OK) {
        snprintf(op, size, "%s", phraseGetDef(PHRASE_NO_SIM));
        LOG_TRACE("get Simcard info error.");
        return;
    }
    Phrases_t      phrase;
    static uint8_t prevOpt    = 0;
    char           opt[2 + 1] = {0};
    memcpy(opt, &simInfo.imsi[3], 2);
    LOG_TRACE("simInfo.imsi = %s", simInfo.imsi);
    uint8_t opType;
    STRING_TO_U16(opt, &opType);
    LOG_TRACE("opt = %s, opType = %d", opt, opType);
    getSimOpNameImsi(opType, op, size);
}

lv_obj_t* ui_dev_info_create() {
    lv_obj_t* menu = uiRowMenu(disp()->screen);
    if (!menu) {
        return NULL;
    }
    DEFINE_STRING(sn, 32);
    OOP_CALL(sys(), getSN, sn, sizeof(sn));
    rowMenuAdd(menu, phraseGetDef(PHRASE_SERIAL), LV_BASE_DIR_AUTO, sn,
               LV_BASE_DIR_AUTO);
    rowMenuAdd(menu, phraseGetDef(PHRASE_MERCHANT_INFO), LV_BASE_DIR_AUTO,
               settings()->terminal.merchantId, LV_BASE_DIR_AUTO);
    rowMenuAdd(menu, phraseGetDef(PHRASE_TERMINAL), LV_BASE_DIR_AUTO,
               settings()->terminal.terminalId, LV_BASE_DIR_AUTO);
    rowMenuAdd(menu, phraseGetDef(PHRASE_MERCHANT), LV_BASE_DIR_AUTO,
               settings()->terminal.merchantName, LV_BASE_DIR_AUTO);
    DEFINE_STRING(imei, 48);
    OOP_CALL(cellular(), getImei, imei, sizeof(imei));
    rowMenuAdd(menu, phraseGetDef(PHRASE_IMEI), LV_BASE_DIR_AUTO, imei,
               LV_BASE_DIR_AUTO);
    DEFINE_STRING(op, 48);
    getOperatorDsc(op, sizeof(op));
    rowMenuAdd(menu, phraseGetDef(PHRASE_OPERATOR), LV_BASE_DIR_AUTO, op,
               LV_BASE_DIR_AUTO);
    rowMenuAdd(menu, phraseGetDef(PHRASE_VERSION), LV_BASE_DIR_AUTO,
               APP_VERSION, LV_BASE_DIR_LTR);
    return menu;
}

void ui_dev_info_show(lv_obj_t* page) { LV_SHOW(page); }

void ui_dev_info_hide(lv_obj_t* page) { LV_HIDE(page); }

void ui_dev_info_destroy(lv_obj_t* page) {
    if (page) {
        lv_obj_delete(page);
    }
}