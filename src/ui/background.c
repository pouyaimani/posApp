#include "background.h"
#include <stddef.h>

static void setupDecorativeObject(lv_obj_t* obj) {
    lv_obj_set_style_border_width(obj, 0, 0);
    lv_obj_set_style_radius(obj, 0, 0);
    lv_obj_set_style_pad_all(obj, 0, 0);
    lv_obj_set_style_shadow_width(obj, 0, 0);

    lv_obj_clear_flag(obj, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(obj, LV_OBJ_FLAG_CLICKABLE);
}

bool uiEmeraldBackgroundCreate(lv_obj_t* parent, UiEmeraldBackground* bg) {
    if (parent == NULL || bg == NULL) {
        return false;
    }

    bg->header = NULL;
    bg->accent = NULL;

    /* Configure the main background. */
    lv_obj_set_style_bg_color(parent, lv_color_hex(UI_COLOR_BG), 0);

    lv_obj_set_style_bg_opa(parent, LV_OPA_COVER, 0);

    lv_obj_set_style_border_width(parent, 0, 0);
    lv_obj_set_style_pad_all(parent, 0, 0);

    lv_obj_clear_flag(parent, LV_OBJ_FLAG_SCROLLABLE);

    /* Dark emerald header. */
    bg->header = lv_obj_create(parent);
    if (bg->header == NULL) {
        return false;
    }

    lv_obj_set_pos(bg->header, 0, 0);
    lv_obj_set_size(bg->header, UI_SCREEN_WIDTH, UI_HEADER_HEIGHT);

    setupDecorativeObject(bg->header);

    lv_obj_set_style_bg_color(bg->header, lv_color_hex(UI_COLOR_HEADER), 0);

    lv_obj_set_style_bg_opa(bg->header, LV_OPA_COVER, 0);

    /* Thin emerald accent line. */
    bg->accent = lv_obj_create(parent);
    if (bg->accent == NULL) {
        lv_obj_del(bg->header);
        bg->header = NULL;
        return false;
    }

    lv_obj_set_pos(bg->accent, 0, UI_HEADER_HEIGHT);

    lv_obj_set_size(bg->accent, UI_SCREEN_WIDTH, UI_ACCENT_HEIGHT);

    setupDecorativeObject(bg->accent);

    lv_obj_set_style_bg_color(bg->accent, lv_color_hex(UI_COLOR_ACCENT), 0);

    lv_obj_set_style_bg_opa(bg->accent, LV_OPA_COVER, 0);

    /*
     * Keep both decorations behind content.
     * Create status labels/icons afterward as siblings
     * of these objects.
     */
    lv_obj_move_background(bg->header);
    lv_obj_move_foreground(bg->accent);

    return true;
}
