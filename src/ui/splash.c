#include "splash.h"

#include <stddef.h>
#include <string.h>
#include "myColor.h"
#include "lvgl.h"
#include "font/myFont.h"
#include "logger.h"

#define MERCHANT_FOOTER_HEIGHT 36
#define MERCHANT_FOOTER_LEFT   12
#define MERCHANT_FOOTER_RIGHT  72
#define MERCHANT_ACCENT_WIDTH  3
#define MERCHANT_ACCENT_HEIGHT 29
#define MERCHANT_TEXT_GAP      13

#define MERCHANT_TEXT_COLOR   UI_COLOR_TEXT
#define MERCHANT_ACCENT_COLOR UI_COLOR_PRIMARY

/* Theme */
#define MENU_BG_COLOR   UI_COLOR_PRIMARY
#define MENU_LINE_COLOR UI_COLOR_BG

/* Relative geometry (percent of container size). */
#define MENU_LINE_WIDTH_PCT   60
#define MENU_LINE_HEIGHT_PCT  9
#define MENU_LINE_SPACING_PCT 22
#define MENU_RADIUS_PCT       20

/* Timing in milliseconds. */
#define MENU_REVEAL_TIME  400
#define MENU_STAGGER_TIME 120
#define MENU_HOLD_TIME    1200

#define MENU_CYCLE_TIME                                                        \
    (MENU_REVEAL_TIME + 2 * MENU_STAGGER_TIME + MENU_HOLD_TIME)

/* Integer interpolation helper. */
static lv_coord_t percentOf(lv_coord_t value, int32_t percent) {
    return (lv_coord_t)(((int32_t)value * percent) / 100);
}

static void menuApplyBaseStyle(lv_obj_t* obj) {
    lv_obj_set_style_border_width(obj, 0, 0);
    lv_obj_set_style_shadow_width(obj, 0, 0);
    lv_obj_set_style_pad_all(obj, 0, 0);

    lv_obj_clear_flag(obj, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(obj, LV_OBJ_FLAG_CLICKABLE);
}

/**
 * @brief Recalculate geometry from the container size.
 */
static void menuUpdateGeometry(UiMenuReveal* icon) {
    if (icon == NULL || icon->container == NULL) {
        return;
    }

    lv_coord_t w = lv_obj_get_width(icon->container);
    lv_coord_t h = lv_obj_get_height(icon->container);

    if (w <= 0 || h <= 0) {
        return;
    }

    lv_coord_t lineWidth = percentOf(w, MENU_LINE_WIDTH_PCT);

    lv_coord_t lineHeight = percentOf(h, MENU_LINE_HEIGHT_PCT);

    if (lineWidth < 1) {
        lineWidth = 1;
    }

    if (lineHeight < 2) {
        lineHeight = 2;
    }

    icon->lineWidth  = lineWidth;
    icon->lineHeight = lineHeight;

    lv_coord_t x = (w - lineWidth) / 2;

    lv_coord_t spacing = percentOf(h, MENU_LINE_SPACING_PCT);

    /*
     * Center the three lines vertically.
     * spacing is the distance between line centers.
     */
    lv_coord_t centerY = h / 2;

    for (uint32_t i = 0; i < UI_MENU_LINE_COUNT; ++i) {

        lv_obj_t* line = icon->lines[i];

        if (line == NULL) {
            continue;
        }

        lv_coord_t y = centerY + ((int32_t)i - 1) * spacing - lineHeight / 2;

        lv_obj_set_pos(line, x, y);
        lv_obj_set_height(line, lineHeight);

        lv_obj_set_style_radius(line, lineHeight / 2, 0);
    }

    lv_obj_set_style_radius(icon->container,
                            percentOf((w < h ? w : h), MENU_RADIUS_PCT), 0);
}

/**
 * @brief Update line widths for one timeline position.
 *
 * Timeline:
 * 0ms   -> first line starts
 * 120ms -> second line starts
 * 240ms -> third line starts
 * 640ms -> all lines complete
 * 1200ms -> restart
 */
static void menuApplyTimeline(UiMenuReveal* icon, int32_t elapsed) {
    if (icon == NULL || icon->container == NULL) {
        return;
    }

    for (uint32_t i = 0; i < UI_MENU_LINE_COUNT; ++i) {

        lv_obj_t* line = icon->lines[i];

        if (line == NULL) {
            continue;
        }

        int32_t localTime = elapsed - (int32_t)i * icon->stagger;

        lv_coord_t width = 0;

        if (localTime >= icon->duration) {
            width = icon->lineWidth;
        } else if (localTime > 0) {
            /*
             * Quadratic ease-out:
             * progress = 1 - (1 - t)^2
             */
            int32_t t = (localTime * 1024) / icon->duration;

            int32_t eased = 2048 * t - t * t;

            width = (lv_coord_t)(((int32_t)icon->lineWidth * eased) /
                                 (1024 * 1024));
        }

        lv_obj_set_width(line, width);
    }
}

/**
 * @brief Master animation callback.
 *
 * LVGL passes the timeline position in milliseconds.
 */
static void menuTimelineExec(void* obj, int32_t elapsed) {
    UiMenuReveal* icon = (UiMenuReveal*)obj;

    if (icon == NULL) {
        return;
    }

    menuApplyTimeline(icon, elapsed);
}

/**
 * @brief Recalculate geometry when container is resized.
 */
static void menuSizeEvent(lv_event_t* event) {
    UiMenuReveal* icon = (UiMenuReveal*)lv_event_get_user_data(event);

    if (icon == NULL) {
        return;
    }

    menuUpdateGeometry(icon);
}

/**
 * @brief Create a scalable menu icon.
 */
bool uiMenuRevealCreate(lv_obj_t* parent, UiMenuReveal* icon, lv_coord_t width,
                        lv_coord_t height) {
    if (parent == NULL || icon == NULL || width <= 0 || height <= 0) {
        return false;
    }

    memset(icon, 0, sizeof(*icon));

    icon->duration = MENU_REVEAL_TIME;
    icon->stagger  = MENU_STAGGER_TIME;
    icon->hold     = MENU_HOLD_TIME;

    icon->container = lv_obj_create(parent);

    if (icon->container == NULL) {
        return false;
    }

    menuApplyBaseStyle(icon->container);

    lv_obj_set_size(icon->container, width, height);

    lv_obj_set_style_bg_color(icon->container, lv_color_hex(MENU_BG_COLOR), 0);

    lv_obj_set_style_bg_opa(icon->container, LV_OPA_100, 0);

    for (uint32_t i = 0; i < UI_MENU_LINE_COUNT; ++i) {

        lv_obj_t* line = lv_obj_create(icon->container);

        if (line == NULL) {
            lv_obj_del(icon->container);
            memset(icon, 0, sizeof(*icon));
            return false;
        }

        icon->lines[i] = line;

        menuApplyBaseStyle(line);

        lv_obj_set_style_bg_color(line, lv_color_hex(MENU_LINE_COLOR), 0);

        lv_obj_set_style_bg_opa(line, LV_OPA_COVER, 0);
    }

    menuUpdateGeometry(icon);

    /* Show full icon before animation starts. */
    menuApplyTimeline(icon, icon->duration + 2 * icon->stagger);

    lv_obj_add_event_cb(icon->container, menuSizeEvent, LV_EVENT_SIZE_CHANGED,
                        icon);

    return true;
}

/**
 * @brief Resize icon and update its lines.
 */
void uiMenuRevealSetSize(UiMenuReveal* icon, lv_coord_t width,
                         lv_coord_t height) {
    if (icon == NULL || icon->container == NULL || width <= 0 || height <= 0) {
        return;
    }

    lv_obj_set_size(icon->container, width, height);

    /*
     * The SIZE_CHANGED event recalculates geometry.
     * Also update explicitly for immediate consistency.
     */
    menuUpdateGeometry(icon);

    if (!icon->running) {
        menuApplyTimeline(icon, icon->duration + 2 * icon->stagger);
    }
}

/**
 * @brief Start the repeating animation.
 */
void uiMenuRevealStart(UiMenuReveal* icon) {
    if (icon == NULL || icon->container == NULL) {
        return;
    }

    lv_anim_del(icon, menuTimelineExec);

    icon->running = true;

    uint32_t revealEnd = icon->duration + 2 * icon->stagger;

    uint32_t cycleTime = revealEnd + icon->hold;

    menuApplyTimeline(icon, 0);

    lv_anim_t anim;
    lv_anim_init(&anim);

    lv_anim_set_var(&anim, icon);
    lv_anim_set_exec_cb(&anim, menuTimelineExec);

    lv_anim_set_values(&anim, 0, (int32_t)cycleTime);

    lv_anim_set_time(&anim, cycleTime);

    lv_anim_set_path_cb(&anim, lv_anim_path_linear);

    lv_anim_set_repeat_count(&anim, LV_ANIM_REPEAT_INFINITE);

    lv_anim_start(&anim);
}

/**
 * @brief Stop animation and show complete icon.
 */
void uiMenuRevealStop(UiMenuReveal* icon) {
    if (icon == NULL) {
        return;
    }

    lv_anim_del(icon, menuTimelineExec);

    icon->running = false;

    menuApplyTimeline(icon, icon->duration + 2 * icon->stagger);
}

/**
 * @brief Destroy the icon safely.
 */
void uiMenuRevealDestroy(UiMenuReveal* icon) {
    if (icon == NULL) {
        return;
    }

    lv_anim_del(icon, menuTimelineExec);

    if (icon->container != NULL) {
        lv_obj_del(icon->container);
    }

    memset(icon, 0, sizeof(*icon));
}

bool merchantFooterCreate(MerchantFooter* footer, lv_obj_t* parent) {
    if (footer == NULL || parent == NULL) {
        return false;
    }

    memset(footer, 0, sizeof(*footer));

    footer->label = lv_label_create(parent);
    if (footer->label == NULL) {
        return false;
    }

    lv_obj_set_width(footer->label, 200);
    lv_label_set_long_mode(footer->label, LV_LABEL_LONG_MODE_SCROLL_CIRCULAR);

    lv_obj_set_style_text_font(footer->label, &FONT_20, 0);
    lv_obj_set_style_text_color(footer->label, lv_color_hex(UI_COLOR_PRIMARY),
                                0);

    lv_obj_set_style_text_align(footer->label, LV_TEXT_ALIGN_CENTER, 0);

    lv_obj_set_style_base_dir(footer->label, LV_BASE_DIR_RTL, 0);

    lv_obj_align(footer->label, LV_ALIGN_BOTTOM_MID, 0, -10);

    return true;
}

void merchantFooterSetName(MerchantFooter* footer, const char* name) {
    if (footer == NULL || footer->label == NULL) {
        return;
    }

    lv_label_set_text(footer->label, name != NULL ? name : "");
}

void merchantFooterSetVisible(MerchantFooter* footer, bool visible) {
    if (footer == NULL) {
        return;
    }

    if (visible) {
        lv_obj_clear_flag(footer->label, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(footer->label, LV_OBJ_FLAG_HIDDEN);
    }
}
