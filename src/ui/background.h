
#ifndef UI_BACKGROUND_H
#define UI_BACKGROUND_H

#include "lvgl.h"
#include <stdint.h>

/* RGB888 theme colors; LVGL converts to RGB565. */
#define UI_COLOR_BG     0xF2F5F3
#define UI_COLOR_HEADER 0x064E3B
#define UI_COLOR_ACCENT 0x10B981
#define UI_COLOR_CARD   0xFFFFFF
#define UI_COLOR_TEXT   0x172B24

#define UI_SCREEN_WIDTH  320
#define UI_SCREEN_HEIGHT 240

#define UI_HEADER_HEIGHT 34
#define UI_ACCENT_HEIGHT 3

typedef struct {
    lv_obj_t* header;
    lv_obj_t* accent;
} UiEmeraldBackground;

/**
 * @brief Create a flat emerald background.
 *
 * The parent should normally be a full-screen LVGL screen.
 *
 * @param parent   Screen/container receiving the background.
 * @param bg       Output handles; must remain valid.
 * @return true on success, false on invalid arguments.
 */
bool uiEmeraldBackgroundCreate(lv_obj_t* parent, UiEmeraldBackground* bg);

#endif