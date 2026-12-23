#ifndef IN_BOX_H_
#define IN_BOX_H_

#include "oop.h"
#include "lvgl.h"

typedef enum {
    INPUT_MODE_GENERAL,
    INPUT_MODE_NUMBERS,
    INPUT_MODE_UPPERCASE,
    INPUT_MODE_LOWERCASE
} UiInputMode;

OOP_CLASS(InputBox) {
    lv_obj_t* main;
    lv_obj_t* textBox;
    lv_obj_t* modeBadge;
    bool      showBadge;
};

void ui_inBox_create(InputBox* inBox, lv_obj_t* parent);

void ui_inBox_setMode(InputBox* inBox, UiInputMode mode);

/** Dim the value label for a placeholder; restore full opacity otherwise. */
void ui_inBox_setPlaceholderStyle(InputBox* inBox, bool enabled);

void ui_inBox_badge_set_visible(InputBox* inBox, bool visible);

void ui_inBox_set_visible(InputBox* inBox, bool visible);

#endif