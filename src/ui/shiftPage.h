#ifndef SHIFT_PAGE_H_
#define SHIFT_PAGE_H_

#include "oop.h"
#include "mylvgl.h"

lv_obj_t* ui_shift_create(lv_obj_t* parent);

void ui_shift_add(lv_obj_t* menu, const char* description, const char* val,
                  lv_text_align_t txtAlign);

void ui_shift_show(lv_obj_t* menu, int latest, const char* sdt, const char* edt,
                   lv_text_align_t sAlign, lv_text_align_t eAlign);

void ui_shift_destroy(lv_obj_t* menu);

#endif