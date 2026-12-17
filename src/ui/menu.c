#include "menu.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "common.h"
#include "display.h"
#include "eventAll.h"
#include "font/myFont.h"
#include "logger.h"
#include "phrases/phrases.h"
#include "state.h"
#include "utility/utility.h"
#include "animFade.h"

/*
 * Keypad-only menu: regular items use one label; toggle items use an
 * unstyled row container and three labels: icon, Persian title, number.
 * This avoids depending on spaces to align proportionally-spaced text.
 * Physical layout from left to right: [icon] [title] [number].
 */
#define MENU_ROW_HEIGHT        32
#define MENU_ROW_TEXT_PAD_TOP  0
#define MENU_ROW_GAP           8
#define MENU_NUMBER_GAP        " "
#define MENU_SELECTOR_EXTRA    8
#define MENU_ICON_COL_WIDTH    24
#define MENU_NUM_COL_WIDTH     28
#define MENU_COL_GAP           6
#define MENU_DETAIL_ROW_HEIGHT 58
#define MENU_CHECK_COL_WIDTH   10

/* The built-in Montserrat font contains LV_SYMBOL_OK / LV_SYMBOL_CLOSE.
 * Use a dedicated icon font; the Persian title continues to use FONT_20.
 * For a smaller firmware image, replace this font with a two-glyph icon font.
 */
#if !defined(LV_FONT_MONTSERRAT_16) || !LV_FONT_MONTSERRAT_16
#error "Enable LV_FONT_MONTSERRAT_16 in lv_conf.h (or provide a symbol font)"
#endif
#define MENU_ICON_FONT (&lv_font_montserrat_16)

/* Disable scrolling animation for immediate keypad feedback. */
#define MENU_SCROLL_ANIM LV_ANIM_OFF

#define MENU_NUM_COL_WIDTH 16
#define MENU_NUMBER_GAP    " "
#define MENU_RLM           "\xE2\x80\x8F"
#define MENU_PADDING_SIZE  8U

/* Shared, immutable after initialization; initialize in the LVGL thread. */
static lv_style_t menuRowStyle;
static bool       menuRowStyleReady = false;

#include <string.h>

static bool isAsciiText(const char* text) {
    if (text == NULL) {
        return true;
    }

    while (*text) {
        if ((uint8_t)*text >= 0x80U) {
            return false;
        }

        ++text;
    }

    return true;
}

static int32_t getTextPadding(const char* text, const lv_font_t* font,
                              int32_t targetWidth, int32_t letterSpace) {
    if (text == NULL || font == NULL) {
        return 0;
    }

    const int32_t textWidth =
        lv_text_get_width(text, strlen(text), font, letterSpace);

    const int32_t spaceWidth =
        lv_text_get_width(" ", 1, font, letterSpace) + letterSpace;

    const int32_t remaining = targetWidth - textWidth;

    if (remaining <= 0 || spaceWidth <= 0) {
        return 0;
    }

    /* Round to the nearest number of spaces. */
    return (remaining + spaceWidth / 2) / spaceWidth;
}

static void ensureRowStyle(void) {
    if (menuRowStyleReady) {
        return;
    }

    lv_style_init(&menuRowStyle);
    lv_style_set_text_font(&menuRowStyle, &FONT_20);
    lv_style_set_text_align(&menuRowStyle, LV_TEXT_ALIGN_RIGHT);
    lv_style_set_pad_top(&menuRowStyle, MENU_ROW_TEXT_PAD_TOP);
    lv_style_set_text_letter_space(&menuRowStyle, 0);
    menuRowStyleReady = true;
}

static bool canAddItem(const Menu* menu) {
    if (menu == NULL || menu->main == NULL) {
        LOG_WARN("menu.addItem: missing menu/container");
        return false;
    }
    if (menu->cnt < 0 || menu->cnt >= MENU_ITEM_MAX) {
        LOG_ERROR("menu.addItem: full, count=%u", (unsigned)menu->cnt);
        return false;
    }
    return true;
}

/* Allocate exactly one LVGL object for a menu row. */
static lv_obj_t* createRow(Menu* menu) {
    lv_obj_t* row = lv_label_create(menu->main);
    if (row == NULL) {
        LOG_ERROR("menu.createRow: label creation failed");
        return NULL;
    }

    lv_obj_add_style(row, &menuRowStyle, 0);
    lv_obj_set_style_base_dir(row, LV_BASE_DIR_RTL, 0);
    lv_label_set_long_mode(row, LV_LABEL_LONG_CLIP);
    lv_obj_set_size(row, lv_pct(100), MENU_ROW_HEIGHT);
    lv_obj_align(row, LV_ALIGN_CENTER, 0, 0);

    /* Flex on menu->main positions the row; no LV_ALIGN is necessary. */
    return row;
}

/* Toggle rows contain independent labels so their fonts and horizontal
 * positions do not depend on the Persian title's character count/width.
 * The row is the navigation/scroll/selector anchor stored in menu->item[]. */
static lv_obj_t* createToggleRow(Menu* menu, uint16_t idx, const char* text,
                                 bool enabled, lv_obj_t** outIcon) {
    *outIcon      = NULL;
    lv_obj_t* row = lv_obj_create(menu->main);
    if (row == NULL) {
        LOG_ERROR("menu.createToggleRow: row allocation failed idx=%u",
                  (unsigned)idx);
        return NULL;
    }

    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, lv_pct(100), MENU_ROW_HEIGHT);
    lv_obj_set_style_base_dir(row, LV_BASE_DIR_LTR, 0);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(row, MENU_COL_GAP, 0);
    lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t* icon   = lv_label_create(row);
    lv_obj_t* title  = lv_label_create(row);
    lv_obj_t* number = lv_label_create(row);
    if (icon == NULL || title == NULL || number == NULL) {
        LOG_ERROR("menu.createToggleRow: label allocation failed idx=%u",
                  (unsigned)idx);
        lv_obj_delete(row); /* Deletes all children created successfully. */
        return NULL;
    }

    /* Physical left column: font supports FontAwesome-based LVGL symbols. */
    lv_obj_set_width(icon, MENU_ICON_COL_WIDTH);
    lv_obj_set_style_text_font(icon, MENU_ICON_FONT, 0);
    lv_obj_set_style_text_align(icon, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_base_dir(icon, LV_BASE_DIR_LTR, 0);
    lv_label_set_text(icon, enabled ? LV_SYMBOL_OK : LV_SYMBOL_CLOSE);

    /* Flexible center column: Persian text, custom font, clipped if too long.
     */
    lv_obj_add_style(title, &menuRowStyle, 0);
    lv_obj_set_style_base_dir(title, LV_BASE_DIR_RTL, 0);
    lv_label_set_long_mode(title, LV_LABEL_LONG_CLIP);
    lv_obj_set_width(title, 1); /* Flex grow determines the actual width. */
    lv_obj_set_flex_grow(title, 1);
    lv_label_set_text(title, text != NULL ? text : "");

    /* Fixed right column: numbers stay aligned even with long titles. */
    lv_obj_add_style(number, &menuRowStyle, 0);
    lv_obj_set_style_base_dir(number, LV_BASE_DIR_LTR, 0);
    lv_obj_set_style_text_align(number, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_width(number, MENU_NUM_COL_WIDTH);
    lv_label_set_text_fmt(number, "%u", (unsigned)(idx + 1U));

    *outIcon = icon;
    return row;
}

static void saveRow(Menu* menu, uint16_t idx, lv_obj_t* row, State* state,
                    MenuItemCallback_t cb, void* user_data, bool toggle) {
    menu->item[idx]     = row;
    menu->state[idx]    = state;
    menu->cb[idx]       = cb;
    menu->userData[idx] = user_data;
    menu->toggle[idx]   = toggle;
    menu->cnt           = (uint16_t)(idx + 1U);
}

void ui_menu_addItem(Menu* menu, const char* text, lv_text_align_t txtAlign,
                     State* state, MenuItemCallback_t cb, void* user_data) {
    (void)txtAlign;

    if (!canAddItem(menu)) {
        return;
    }

    ensureRowStyle();

    const uint16_t idx = menu->cnt;

    lv_obj_t* row = createRow(menu);

    if (row == NULL) {
        return;
    }

    char number[8];
    char padding[MENU_PADDING_SIZE];

    lv_snprintf(number, sizeof(number), "%u", (unsigned)(idx + 1U));

    ui_text_getPixelPadding(padding, sizeof(padding), number, &FONT_20,
                            MENU_NUM_COL_WIDTH);

    const char* title = text != NULL ? text : "";

    if (isAsciiText(title)) {

        /* English / ASCII titles */
        lv_obj_set_style_base_dir(row, LV_BASE_DIR_LTR, 0);

        lv_label_set_text_fmt(row, "%s" MENU_NUMBER_GAP " - %s%s", title,
                              padding, number);

    } else {

        /* Persian / mixed Unicode titles */
        lv_obj_set_style_base_dir(row, LV_BASE_DIR_RTL, 0);

        lv_label_set_text_fmt(
            row, "%s" MENU_RLM "%s" MENU_RLM " - " MENU_NUMBER_GAP "%s", number,
            padding, title);
    }

    saveRow(menu, idx, row, state, cb, user_data, false);

    LOG_UI("menu.addItem: added index=%u", (unsigned)idx);
}

void ui_menu_add_on_off_item(Menu* menu, const char* text, bool toggle,
                             State* state, MenuItemCallback_t cb,
                             void* user_data) {
    if (!canAddItem(menu)) {
        return;
    }

    ensureRowStyle();
    const uint16_t idx  = (uint16_t)menu->cnt;
    lv_obj_t*      icon = NULL;
    lv_obj_t*      row  = createToggleRow(menu, idx, text, toggle, &icon);
    if (row == NULL) {
        return;
    }

    saveRow(menu, idx, row, state, cb, user_data, toggle);
    menu->toggleIcon[idx] = icon;
    lv_label_set_text(menu->toggleIcon[idx],
                      toggle ? LV_SYMBOL_OK : LV_SYMBOL_CLOSE);
    lv_obj_set_style_text_color(menu->toggleIcon[idx],
                                toggle ? lv_palette_main(LV_PALETTE_GREEN)
                                       : lv_palette_main(LV_PALETTE_RED),
                                0);
    LOG_UI("menu.addOnOffItem: added index=%u enabled=%d row=%p icon=%p",
           (unsigned)idx, (int)toggle, (void*)row, (void*)icon);
}

static void showSelector(Menu* menu) {
    if (menu == NULL || menu->main == NULL || menu->selector == NULL ||
        menu->cnt == 0U || menu->idx >= menu->cnt ||
        menu->item[menu->idx] == NULL) {
        return;
    }

    /* This is needed to position an overlay relative to a flex child. */
    lv_obj_update_layout(menu->main);

    lv_obj_t*     row    = menu->item[menu->idx];
    const int32_t height = lv_obj_get_height(row);

    lv_obj_set_size(menu->selector, lv_pct(103), height + MENU_SELECTOR_EXTRA);
    lv_obj_align_to(menu->selector, row, LV_ALIGN_CENTER, 0, 0);
    lv_obj_clear_flag(menu->selector, LV_OBJ_FLAG_HIDDEN);
}

void ui_menu_handleItem(Menu* menu, Key_t key) {
    if (menu == NULL || menu->main == NULL || menu->cnt == 0U) {
        return;
    }
    if (key != KEY_UP && key != KEY_DOWN) {
        return;
    }

    if (menu->idx >= menu->cnt) {
        menu->idx = 0;
    }

    const uint16_t previous = menu->idx;
    if (key == KEY_UP) {
        menu->idx = (menu->idx == 0U) ? (uint16_t)(menu->cnt - 1U)
                                      : (uint16_t)(menu->idx - 1U);
    } else {
        menu->idx = ((uint16_t)(menu->idx + 1U) >= menu->cnt)
                        ? 0U
                        : (uint16_t)(menu->idx + 1U);
    }

    showSelector(menu);
    if (menu->item[menu->idx] != NULL) {
        lv_obj_scroll_to_view(menu->item[menu->idx], MENU_SCROLL_ANIM);
    }
    LOG_UI("menu.handleItem: index=%u -> %u", (unsigned)previous,
           (unsigned)menu->idx);
}

#define MENU_SHOW_ANIM_MS 40

void ui_menu_show(Menu* menu) {
    if (!ui_menu_validate(menu))
        return;

    menu->idx = 0;

    lv_obj_clear_flag(menu->main, LV_OBJ_FLAG_HIDDEN);

    if (menu->cnt > 0) {
        showSelector(menu);
    }

    lv_obj_fade_in(menu->main, MENU_SHOW_ANIM_MS, 0);
    // ui_show_animated(menu->main);

    LOG_UI("menu.show: fade-in started");
}

void ui_menu_hide(Menu* menu) {
    if (menu != NULL && menu->main != NULL) {
        lv_obj_add_flag(menu->main, LV_OBJ_FLAG_HIDDEN);
    }
}

int ui_menu_get_idx(Menu* menu) { return menu != NULL ? (int)menu->idx : -1; }

void ui_menu_set_checked(Menu* menu, int newIdx) {
    if (menu == NULL || menu->main == NULL || menu->checker == NULL ||
        newIdx < 0 || (uint16_t)newIdx >= menu->cnt ||
        menu->item[newIdx] == NULL) {
        return;
    }

    lv_obj_update_layout(menu->main);
    lv_obj_set_width(menu->checker, lv_pct(95));
    lv_obj_set_style_text_align(menu->checker, LV_TEXT_ALIGN_LEFT, 0);
    lv_obj_align_to(menu->checker, menu->item[newIdx], LV_ALIGN_CENTER, 0, 0);
    lv_obj_clear_flag(menu->checker, LV_OBJ_FLAG_HIDDEN);
    menu->selected = (uint16_t)newIdx;
}

void ui_menu_toggle(Menu* menu, int idx) {
    if (menu == NULL || menu->main == NULL || idx < 0 || idx >= menu->cnt ||
        idx >= MENU_ITEM_MAX || menu->item[idx] == NULL ||
        menu->toggleIcon[idx] == NULL) {
        LOG_WARN("menu.toggle: invalid/non-toggle row idx=%d", idx);
        return;
    }

    const bool next = !menu->toggle[idx];
    lv_label_set_text(menu->toggleIcon[idx],
                      next ? LV_SYMBOL_OK : LV_SYMBOL_CLOSE);
    lv_obj_set_style_text_color(menu->toggleIcon[idx],
                                next ? lv_palette_main(LV_PALETTE_GREEN)
                                     : lv_palette_main(LV_PALETTE_RED),
                                0);
    menu->toggle[idx] = next;
    LOG_UI("menu.toggle: index=%d enabled=%d", idx, (int)next);
}

int8_t ui_menu_create(Menu* menu, lv_obj_t* parent, const char* title) {
    if (menu == NULL || parent == NULL) {
        LOG_WARN("menu.create: null menu/parent");
        return ERR_NULL_PARAMETER;
    }

    ensureRowStyle();

    menu->cnt           = 0U;
    menu->idx           = 0U;
    menu->selected      = 0U;
    menu->checkEnable   = false;
    menu->onlyCheckable = false;
    menu->togglable     = false;
    menu->main          = NULL;
    menu->selector      = NULL;
    menu->checker       = NULL;
    menu->title         = title;

    for (size_t i = 0; i < MENU_ITEM_MAX; ++i) {
        menu->item[i]       = NULL;
        menu->toggleIcon[i] = NULL;
        menu->cb[i]         = NULL;
        menu->state[i]      = NULL;
        menu->userData[i]   = NULL;
        menu->toggle[i]     = false;
    }

    menu->main = lv_obj_create(parent);
    if (menu->main == NULL) {
        LOG_ERROR("menu.create: container allocation failed");
        return ERR_NULL_PARAMETER; /* Replace if project has an OOM code. */
    }

    lv_obj_set_size(menu->main, lv_pct(97), lv_pct(95));
    lv_obj_align(menu->main, LV_ALIGN_CENTER, 0, 0);
    lv_obj_set_scroll_dir(menu->main, LV_DIR_VER);
    lv_obj_set_style_pad_top(menu->main, 5, 0);
    lv_obj_set_style_pad_bottom(menu->main, 20, 0);
    lv_obj_set_style_pad_left(menu->main, 4, 0);
    lv_obj_set_style_pad_right(menu->main, 4, 0);
    lv_obj_set_flex_flow(menu->main, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(menu->main, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_row(menu->main, MENU_ROW_GAP, 0);
    lv_obj_set_style_base_dir(menu->main, LV_BASE_DIR_RTL, 0);

    lv_obj_set_style_bg_opa(menu->main, LV_OPA_0, 0);

    menu->selector = lv_obj_create(menu->main);
    if (menu->selector == NULL) {
        LOG_ERROR("menu.create: selector allocation failed");
        goto allocation_error;
    }
    lv_obj_add_flag(menu->selector, LV_OBJ_FLAG_IGNORE_LAYOUT);
    lv_obj_clear_flag(menu->selector,
                      LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(menu->selector, lv_color_hex(UI_COLOR_ACCENT), 0);
    lv_obj_set_style_bg_opa(menu->selector, LV_OPA_20, 0);
    lv_obj_set_style_border_width(menu->selector, 0, 0);
    lv_obj_set_style_radius(menu->selector, 16, 0);
    lv_obj_move_background(menu->selector);
    lv_obj_add_flag(menu->selector, LV_OBJ_FLAG_HIDDEN);

    menu->checker = lv_label_create(menu->main);
    if (menu->checker == NULL) {
        LOG_ERROR("menu.create: checker allocation failed");
        goto allocation_error;
    }
    lv_obj_set_style_text_font(menu->checker, MENU_ICON_FONT, 0);
    lv_label_set_text(menu->checker, LV_SYMBOL_OK);
    lv_obj_add_flag(menu->checker, LV_OBJ_FLAG_IGNORE_LAYOUT);
    lv_obj_add_flag(menu->checker, LV_OBJ_FLAG_HIDDEN);

    lv_obj_add_flag(menu->main, LV_OBJ_FLAG_HIDDEN);
    LOG_UI("menu.create: initialized menu=%p main=%p", (void*)menu,
           (void*)menu->main);
    return ERR_OK;

allocation_error:
    lv_obj_delete(menu->main); /* Also deletes any created child objects. */
    menu->main     = NULL;
    menu->selector = NULL;
    menu->checker  = NULL;
    return ERR_NULL_PARAMETER; /* Replace if project has an OOM code. */
}

void ui_menu_destroy(Menu* menu) {
    if (menu == NULL) {
        return;
    }

    if (menu->main != NULL && lv_obj_is_valid(menu->main)) {
        lv_obj_delete(menu->main);
    }

    menu->main          = NULL;
    menu->selector      = NULL;
    menu->checker       = NULL;
    menu->cnt           = 0U;
    menu->idx           = 0U;
    menu->selected      = 0U;
    menu->checkEnable   = false;
    menu->onlyCheckable = false;
    menu->togglable     = false;
    for (size_t i = 0; i < MENU_ITEM_MAX; ++i) {
        menu->item[i]       = NULL;
        menu->toggleIcon[i] = NULL;
        menu->state[i]      = NULL;
        menu->cb[i]         = NULL;
        menu->userData[i]   = NULL;
        menu->toggle[i]     = false;
        menu->detail[i]     = NULL;
    }
    LOG_UI("menu.destroy: completed menu=%p", (void*)menu);
}

void ui_menu_on_off(Menu* menu, lv_obj_t* parent, MenuItemCallback_t cb,
                    void* userData, const char* title) {
    if (ui_menu_create(menu, parent, title) != ERR_OK) {
        return;
    }
    ui_menu_addItem(menu, phraseGetDef(PHRASE_ENABLE), LV_TEXT_ALIGN_RIGHT,
                    NULL, cb, userData);
    ui_menu_addItem(menu, phraseGetDef(PHRASE_DISABLE), LV_TEXT_ALIGN_RIGHT,
                    NULL, cb, userData);
    menu->onlyCheckable = true;
}

void ui_menu_togglable(Menu* menu, lv_obj_t* parent, const char* title) {
    if (ui_menu_create(menu, parent, title) != ERR_OK) {
        return;
    }
    menu->togglable = true;
}

bool ui_menu_validate(const Menu* menu) {
    return menu != NULL && menu->main != NULL && lv_obj_is_valid(menu->main);
}

void ui_menu_set_item_detail(Menu* menu, int idx, const char* detail,
                             lv_color_t color) {
    if (!ui_menu_validate(menu) || idx < 0 || idx >= MENU_ITEM_MAX ||
        idx >= menu->cnt || menu->detail[idx] == NULL) {
        return;
    }

    lv_label_set_text(menu->detail[idx], detail != NULL ? detail : "");

    lv_obj_set_style_text_color(menu->detail[idx], color, 0);
}

void ui_menu_addItemWithDetail(Menu* menu, const char* text, const char* detail,
                               State* state, MenuItemCallback_t cb,
                               void* user_data) {
    if (!canAddItem(menu))
        return;

    ensureRowStyle();

    const uint16_t idx = (uint16_t)menu->cnt;

    lv_obj_t* row = lv_obj_create(menu->main);
    if (row == NULL)
        return;

    lv_obj_remove_style_all(row);
    lv_obj_align(row, LV_ALIGN_CENTER, 0, 0);
    lv_obj_set_size(row, lv_pct(100), MENU_DETAIL_ROW_HEIGHT);
    lv_obj_set_style_base_dir(row, LV_BASE_DIR_LTR, 0);

    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);

    /* Reserve space for the existing checker. */
    lv_obj_set_style_pad_left(row, 0, 0);
    lv_obj_set_style_pad_column(row, MENU_COL_GAP, 0);

    lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t* body   = lv_obj_create(row);
    lv_obj_t* number = lv_label_create(row);

    if (body == NULL || number == NULL) {
        lv_obj_delete(row);
        return;
    }

    /* Title and detail container. */
    lv_obj_remove_style_all(body);
    lv_obj_set_size(body, 1, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(body, 1);
    lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(body, 0, 0);

    lv_obj_clear_flag(body, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t* title  = lv_label_create(body);
    lv_obj_t* status = lv_label_create(body);

    if (title == NULL || status == NULL) {
        lv_obj_delete(row);
        return;
    }

    /* Title label. */
    lv_obj_add_style(title, &menuRowStyle, 0);
    lv_obj_set_width(title, lv_pct(100));
    lv_obj_set_style_base_dir(title, LV_BASE_DIR_RTL, 0);
    lv_label_set_long_mode(title, LV_LABEL_LONG_CLIP);
    lv_label_set_text(title, text != NULL ? text : "");

    /* Detail label. */
    lv_obj_add_style(status, &menuRowStyle, 0);
    lv_obj_set_width(status, lv_pct(100));
    lv_obj_set_style_base_dir(status, LV_BASE_DIR_RTL, 0);
    lv_obj_set_style_text_color(status, lv_palette_main(LV_PALETTE_GREY), 0);
    lv_label_set_long_mode(status, LV_LABEL_LONG_CLIP);
    lv_label_set_text(status, detail != NULL ? detail : "");

    /* Number label. */
    lv_obj_add_style(number, &menuRowStyle, 0);
    lv_obj_set_width(number, MENU_NUM_COL_WIDTH);
    lv_obj_set_style_base_dir(number, LV_BASE_DIR_LTR, 0);
    lv_label_set_text_fmt(number, "%u", (unsigned)(idx + 1U));

    saveRow(menu, idx, row, state, cb, user_data, false);

    menu->detail[idx] = status;
}