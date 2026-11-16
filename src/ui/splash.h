
#ifndef UI_SPLASH_H
#define UI_SPLASH_H

#include "lvgl.h"
#include <stdbool.h>
#include <stdint.h>

#define UI_MENU_LINE_COUNT 3

typedef struct {
    lv_obj_t* label;
} MerchantFooter;

typedef struct {
    lv_obj_t* container;
    lv_obj_t* lines[UI_MENU_LINE_COUNT];

    lv_coord_t lineWidth;
    lv_coord_t lineHeight;

    uint16_t duration;
    uint16_t stagger;
    uint16_t hold;

    bool running;
} UiMenuReveal;

/**
 * @brief Create a scalable, animated menu icon.
 *
 * @param parent Parent LVGL object.
 * @param icon   Caller-owned icon context.
 * @param width  Initial container width.
 * @param height Initial container height.
 */
bool uiMenuRevealCreate(lv_obj_t* parent, UiMenuReveal* icon, lv_coord_t width,
                        lv_coord_t height);

/**
 * @brief Resize icon and recalculate its geometry.
 *
 * Can be called while the animation is running.
 */
void uiMenuRevealSetSize(UiMenuReveal* icon, lv_coord_t width,
                         lv_coord_t height);

/**
 * @brief Start the repeating staggered reveal.
 */
void uiMenuRevealStart(UiMenuReveal* icon);

/**
 * @brief Stop animation and show all lines.
 */
void uiMenuRevealStop(UiMenuReveal* icon);

/**
 * @brief Delete icon and its children.
 */
void uiMenuRevealDestroy(UiMenuReveal* icon);

bool merchantFooterCreate(MerchantFooter* footer, lv_obj_t* parent);

void merchantFooterSetName(MerchantFooter* footer, const char* name);

void merchantFooterSetVisible(MerchantFooter* footer, bool visible);

#endif