#ifndef STATUSBAR_H_
#define STATUSBAR_H_

#include "oop.h"
#include "myColor.h"
#include <stdbool.h>

// #define STBAR_ROOT_BG          0xF8F5FA        /* #F8F5FA */
// #define STBAR_CAPSULE_BG       UI_COLOR_ACCENT /* #EEE4F5 */
// #define STBAR_CAPSULE_BG_OPA   LV_OPA_0        /* #F8F5FA */
// #define STBAR_TEXT_COLOR       0x652D90        /* #652D90 */
// #define STBAR_ICON_COLOR       0x8545B5        /* #8545B5 */

/* Style A: thin divider; all sizing/alignment owned by status bar. */
#define STBAR_HEIGHT                32
#define STBAR_DIVIDER_MARGIN_X      0
#define STBAR_DIVIDER_THICKNESS     3
#define STBAR_DIVIDER_BOTTOM_OFFSET 0
#define STBAR_DIVIDER_RADIUS        1
#define STBAR_ROOT_BG               UI_COLOR_BG      /* #F8F5FA */
#define STBAR_DIVIDER_COLOR         UI_COLOR_PRIMARY /* #4f0076 */
#define STBAR_TEXT_COLOR            UI_COLOR_TEXT    /* #652D90 */
#define STBAR_ICON_COLOR            UI_COLOR_TEXT    /* #000000 */

/* Original indicator alignment offsets, intentionally unchanged. */
#define STBAR_BATTERY_X  (-15)
#define STBAR_BATTERY_Y  0
#define STBAR_WIFI_X     (-45)
#define STBAR_WIFI_Y     0
#define STBAR_SOUND_X    (-68)
#define STBAR_SOUND_Y    0
#define STBAR_OPERATOR_X 30
#define STBAR_OPERATOR_Y 2
#define STBAR_CELL_X     5
#define STBAR_CELL_Y     2

/* Legacy date/day/time carousel, centered as before. */
#define STBAR_INFO_WIDTH_PCT  60
#define STBAR_INFO_HEIGHT_PCT 90
#define STBAR_INFO_OFFSET_Y   0
#define STBAR_SCROLL_TIME_MS  300

/* Set 0 to use icon asset colors as-is. */
#define STBAR_RECOLOR_ICONS 1

typedef enum { STBAR_INFO_DATE_TIME, STBAR_INFO } StatusBarInfoMode_t;

OOP_CLASS(StatusBar) {
    int dummy;
    OOP_METHOD(void, enDateTimeMode);
    OOP_METHOD(void, setInfo, const char*);
    OOP_METHOD(void, setSoundVolume, int);
    OOP_METHOD(void, updateVolume);
    OOP_METHOD(void, setCellularOperator, const char*);
    OOP_METHOD(void, enCellularRefresh, bool);
};

OOP_CTOR(StatusBar);

StatusBar* statusBar();

#endif