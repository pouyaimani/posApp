#include "inbox.h"
#include "display/display.h"
#include "font/myFont.h"
#include "common.h"
#include "logger.h"
#include "myColor.h"

#define INPUT_BOX_HEIGHT 52
#define INPUT_BOX_WIDTH  270
#define INPUT_BOX_RADIUS 10

#define INPUT_BOX_BG_COLOR     UI_COLOR_PRIMARY
#define INPUT_BOX_BDGG_COLOR   UI_COLOR_LIGHT_ACCENT
#define INPUT_BOX_BORDER_COLOR UI_COLOR_PRIMARY
#define INPUT_BOX_TEXT_COLOR   UI_COLOR_TEXT

static void ui_inBox_createModeBadge(InputBox* inBox, lv_obj_t* parent) {
    if (inBox == NULL || parent == NULL || inBox->main == NULL) {
        return;
    }

    inBox->modeBadge = lv_label_create(parent);
    if (inBox->modeBadge == NULL) {
        return;
    }

    lv_obj_set_style_text_font(inBox->modeBadge, &FONT_16, 0);

    lv_obj_set_style_text_color(inBox->modeBadge, lv_color_white(), 0);

    lv_obj_set_style_text_align(inBox->modeBadge, LV_TEXT_ALIGN_CENTER, 0);

    lv_obj_set_style_base_dir(inBox->modeBadge, LV_BASE_DIR_LTR, 0);

    lv_obj_set_style_bg_color(inBox->modeBadge,
                              lv_color_hex(INPUT_BOX_BDGG_COLOR), 0);

    lv_obj_set_style_bg_opa(inBox->modeBadge, LV_OPA_100, 0);

    lv_obj_set_style_radius(inBox->modeBadge, 6, 0);

    lv_obj_set_style_pad_hor(inBox->modeBadge, 6, 0);

    lv_obj_set_style_pad_ver(inBox->modeBadge, 2, 0);

    lv_label_set_text(inBox->modeBadge, "Aa1");

    lv_obj_clear_flag(inBox->modeBadge, LV_OBJ_FLAG_CLICKABLE);

    /* Badge overlaps the input box's top-right border. */
    lv_obj_align_to(inBox->modeBadge, inBox->main, LV_ALIGN_OUT_TOP_RIGHT, -8,
                    9);
}

void ui_inBox_create(InputBox* inBox, lv_obj_t* parent) {
    if (inBox == NULL || parent == NULL) {
        return;
    }

    inBox->main = lv_obj_create(parent);

    if (inBox->main == NULL) {
        return;
    }

    lv_obj_set_size(inBox->main, INPUT_BOX_WIDTH, INPUT_BOX_HEIGHT);

    /* Minimal lavender input surface */
    lv_obj_set_style_bg_color(inBox->main, lv_color_hex(INPUT_BOX_BG_COLOR), 0);

    lv_obj_set_style_bg_opa(inBox->main, LV_OPA_10, 0);

    lv_obj_set_style_border_color(inBox->main,
                                  lv_color_hex(INPUT_BOX_BORDER_COLOR), 0);

    lv_obj_set_style_border_opa(inBox->main, LV_OPA_100, 0);

    lv_obj_set_style_border_width(inBox->main, 2, 0);

    lv_obj_set_style_radius(inBox->main, INPUT_BOX_RADIUS, 0);

    lv_obj_set_style_shadow_width(inBox->main, 0, 0);

    lv_obj_set_style_pad_all(inBox->main, 4, 0);

    lv_obj_clear_flag(inBox->main, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_clear_flag(inBox->main, LV_OBJ_FLAG_CLICKABLE);

    /* Input value label */
    inBox->textBox = lv_label_create(inBox->main);

    if (inBox->textBox == NULL) {
        lv_obj_del(inBox->main);
        inBox->main = NULL;
        return;
    }

    lv_obj_set_width(inBox->textBox, INPUT_BOX_WIDTH - 16);

    lv_label_set_long_mode(inBox->textBox, LV_LABEL_LONG_SCROLL);

    lv_obj_set_style_text_font(inBox->textBox, &FONT_20, 0);

    lv_obj_set_style_text_color(inBox->textBox,
                                lv_color_hex(INPUT_BOX_TEXT_COLOR), 0);

    lv_obj_set_style_text_align(inBox->textBox, LV_TEXT_ALIGN_CENTER, 0);

    lv_obj_align(inBox->textBox, LV_ALIGN_CENTER, 0, 0);

    lv_label_set_text(inBox->textBox, "");

    ui_inBox_createModeBadge(inBox, parent);
}

void ui_inBox_setPlaceholderStyle(InputBox* inBox, bool enabled) {
    if (!inBox || !inBox->textBox) {
        return;
    }

    lv_obj_set_style_text_opa(inBox->textBox, enabled ? LV_OPA_40 : LV_OPA_100,
                              0);
}

void ui_inBox_setMode(InputBox* inBox, UiInputMode mode) {
    if (inBox == NULL || inBox->modeBadge == NULL) {
        return;
    }

    const char* badgeText;

    switch (mode) {
    case INPUT_MODE_NUMBERS:
        badgeText = "123";
        break;

    case INPUT_MODE_UPPERCASE:
        badgeText = "ABC";
        break;

    case INPUT_MODE_LOWERCASE:
        badgeText = "abc";
        break;

    case INPUT_MODE_GENERAL:
    default:
        badgeText = "Aa1";
        break;
    }

    lv_label_set_text(inBox->modeBadge, badgeText);

    /* Keep the badge right-aligned when its width changes. */
    lv_obj_align_to(inBox->modeBadge, inBox->main, LV_ALIGN_OUT_TOP_RIGHT, -8,
                    9);
}

void ui_inBox_set_visible(InputBox* inBox, bool visible) {
    if (!inBox)
        return;

    if (visible) {
        lv_obj_clear_flag(inBox->main, LV_OBJ_FLAG_HIDDEN);
        if (inBox->showBadge)
            lv_obj_clear_flag(inBox->modeBadge, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(inBox->main, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(inBox->modeBadge, LV_OBJ_FLAG_HIDDEN);
    }
}

void ui_inBox_badge_set_visible(InputBox* inBox, bool visible) {
    if (!inBox)
        return;
    inBox->showBadge = visible;

    if (visible) {
        lv_obj_clear_flag(inBox->modeBadge, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(inBox->modeBadge, LV_OBJ_FLAG_HIDDEN);
    }
}