#include "shiftPage.h"
#include "font/myFont.h"
#include "common.h"
#include "phrases/phrases.h"
#include "myColor.h"

void ui_shift_add(lv_obj_t* menu, const char* description, const char* val,
                  lv_text_align_t txtAlign) {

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

lv_obj_t* ui_shift_create(lv_obj_t* parent) {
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

void ui_shift_show(lv_obj_t* menu, int latest, const char* sdt, const char* edt,
                   lv_text_align_t sAlign, lv_text_align_t eAlign) {
    char strNum[6];
    intToStr(latest + 1, strNum, 6);
    ui_shift_add(menu, phraseGetDef(PHRASE_ASHIFT_NUM), strNum,
                 LV_TEXT_ALIGN_CENTER);
    DEFINE_STRING(dsc, 36);
    snprintf(dsc, sizeof(dsc), "%s  ", phraseGetDef(PHRASE_BEG_DT));
    ui_shift_add(menu, dsc, sdt, sAlign);
    memset(dsc, 0, sizeof(dsc));
    snprintf(dsc, sizeof(dsc), "%s  ", phraseGetDef(PHRASE_FIN_DT));
    ui_shift_add(menu, dsc, edt, eAlign);
    LV_SHOW(menu);
}

void ui_shift_destroy(lv_obj_t* menu) {
    LV_HIDE(menu);
    if (menu) {
        lv_obj_delete(menu);
        menu = NULL;
    }
}