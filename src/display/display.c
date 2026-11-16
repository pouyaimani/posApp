#include "config.h"
#include "display.h"
#include "sys/sys.h"
#include "touchpad/touchpad.h"
#include "logger.h"
#include "common.h"

#define SCREEN_SIZE     DISP_HOR_RES* DISP_VER_RES
#define BYTES_PER_PIXEL 2

#define BYTE_PER_PIXEL                                                         \
    (LV_COLOR_FORMAT_GET_SIZE(LV_COLOR_FORMAT_RGB565)) /*will be 2 for RGB565  \
                                                        */
#define LV_BUFFER_SIZE (DISP_HOR_RES * 30) * BYTE_PER_PIXEL

#define STATUS_BAR_WIDTH  DISP_HOR_RES
#define STATUS_BAR_HEIGHT 30

static Display   display;
static Touchpad* tp;
// Display buffer
static uint8_t* buffer;

static volatile bool isFlushEnabled;

static lv_indev_t* indevTp;

static void initBuffer() {
    buffer = MEM_ALLOC(LV_BUFFER_SIZE);
    LV_ASSERT_MALLOC(buffer);
    memset(buffer, 0, LV_BUFFER_SIZE);
}

static void dispFlush(lv_display_t* disp, const lv_area_t* area,
                      uint8_t* cmap) {
    OOP_CALL(sys(), flushDisplay, area->x1, area->x2, area->y1, area->y2, cmap);
    // Inform the graphics library that you are ready with the flushing
    lv_display_flush_ready(disp);
}

/*Will be called by the library to read the touchpad*/
static void tpCb(lv_indev_t* indev_drv, lv_indev_data_t* data) {
    static lv_coord_t last_x = 0;
    static lv_coord_t last_y = 0;
    OOP_CALL(tp, read);

    data->state =
        tp->state == TP_STATE_PRESS ? LV_INDEV_STATE_PR : LV_INDEV_STATE_REL;

    /*Set the last pressed coordinates*/
    data->point.x = tp->x;
    data->point.y = tp->y;
}

#if LV_USE_LOG
void lvLogCb(lv_log_level_t level, const char* buf) {
    OOP_CALL(sys(), logOut, buf, 0, NULL);
}
#endif

static void testPurpleColors(lv_obj_t* parent) {
    static const uint32_t colors[] = {
        0x652D90, // Original
        0x8545B5, // Brighter
        0x9855CC, // Vivid
        0xA66AD6, // Light
        0xB785DF  // Lavender
    };

    if (parent == NULL) {
        return;
    }

    for (uint32_t i = 0; i < 5; i++) {
        lv_obj_t* obj = lv_obj_create(parent);

        lv_obj_set_pos(obj, i * 64, 0);
        lv_obj_set_size(obj, 64, 240);

        lv_obj_set_style_bg_color(obj, lv_color_hex(colors[i]), 0);
        lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);

        lv_obj_set_style_border_width(obj, 0, 0);
        lv_obj_set_style_radius(obj, 0, 0);
        lv_obj_set_style_pad_all(obj, 0, 0);
        lv_obj_set_style_shadow_width(obj, 0, 0);

        lv_obj_clear_flag(obj, LV_OBJ_FLAG_SCROLLABLE);
    }
}

static void displayInit() {
    LOG_TRACE("Initializing display starts ...");

    initBuffer();
    // init LVGL
    LOG_TRACE("Initializing LVGL ...");
#if LV_USE_LOG
    lv_log_register_print_cb(lvLogCb);
#endif
    lv_init();

    LOG_TRACE("Creating display ...");
    lv_display_t* lv_disp = lv_display_create(DISP_HOR_RES, DISP_VER_RES);
    lv_display_set_default(lv_disp);
    lv_display_set_buffers(lv_disp, buffer, NULL, (DISP_HOR_RES * 60),
                           LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(lv_disp, dispFlush);

    /*------------------
     * Touchpad
     * -----------------*/
    indevTp = lv_indev_create();
    lv_indev_set_type(indevTp, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(indevTp, tpCb);
    lv_indev_set_display(indevTp, lv_disp);

    display.lvDispDrv = lv_disp;

    LOG_TRACE("Loading main screen ...");

    /* Main LVGL screen */
    display.fscreen = lv_obj_create(NULL);
    lv_screen_load(display.fscreen);

    lv_obj_set_size(display.fscreen, DISP_HOR_RES, DISP_VER_RES);
    lv_obj_set_style_bg_color(display.fscreen, lv_color_hex(UI_COLOR_PRIMARY),
                              0);
    lv_obj_set_style_pad_all(display.fscreen, 0, 0);
    lv_obj_set_style_border_width(display.fscreen, 0, 0);

    LV_SCROLL_DISABLE(display.fscreen);
    LV_CLICK_DISABLE(display.fscreen);

    /* Rounded display background */
    lv_obj_t* clippedCorner = lv_obj_create(display.fscreen);

    lv_obj_set_size(clippedCorner, DISP_HOR_RES - 4, DISP_VER_RES - 4);

    lv_obj_center(clippedCorner);

    LV_SET_BG_COLOR(clippedCorner, UI_COLOR_BG);
    LV_SET_BORDER_COLOR(clippedCorner, UI_COLOR_BG);

    lv_obj_set_style_radius(clippedCorner, 5, 0);
    lv_obj_set_style_pad_all(clippedCorner, 0, 0);

    LV_SCROLL_DISABLE(clippedCorner);
    LV_CLICK_DISABLE(clippedCorner);

    /*
     * Vertical layout:
     *
     * +----------------------------+
     * | Status bar                 | Fixed height
     * +----------------------------+
     * |                            |
     * | Main content               | Remaining height
     * |                            |
     * +----------------------------+
     */
    lv_obj_set_flex_flow(clippedCorner, LV_FLEX_FLOW_COLUMN);

    lv_obj_set_style_pad_row(clippedCorner, 0, 0);

    /* Status bar */
    display.statusbar = lv_obj_create(clippedCorner);

    lv_obj_set_width(display.statusbar, lv_pct(100));
    lv_obj_set_height(display.statusbar, STATUS_BAR_HEIGHT);

    lv_obj_set_style_pad_all(display.statusbar, 0, 0);
    lv_obj_set_style_border_width(display.statusbar, 0, 0);

    LV_SCROLL_DISABLE(display.statusbar);
    LV_CLICK_DISABLE(display.statusbar);

    /* Your statusBar constructor configures its appearance */
    statusBar();

    /* Main content screen */
    display.screen = lv_obj_create(clippedCorner);

    lv_obj_set_width(display.screen, lv_pct(100));

    /* Automatically occupy all remaining vertical space */
    lv_obj_set_flex_grow(display.screen, 1);

    lv_obj_set_style_bg_color(display.screen, lv_color_hex(UI_COLOR_BG), 0);

    lv_obj_set_style_border_width(display.screen, 0, 0);
    lv_obj_set_style_pad_all(display.screen, 0, 0);

    LV_SCROLL_DISABLE(display.screen);
    LV_CLICK_DISABLE(display.screen);

    LOG_TRACE("Initializing display finished ...");
}

static void displayUpdate() {
    // Previous tick
    static uint32_t ptick = 0;
    CALL_ONCE(ptick = GET_TICK(););
    // Current tick
    uint32_t ctick   = GET_TICK();
    uint32_t elapsed = ctick - ptick;
    lv_tick_inc(elapsed);
    ptick = ctick;
    // LVGL timer handler
    lv_task_handler();
}

static void refreshNow() { lv_refr_now(display.lvDispDrv); }

OOP_CTOR(Display) {
    LOG_TRACE("Display constructor ...");
    self->init       = displayInit;
    self->update     = displayUpdate;
    self->refreshNow = refreshNow;
    tp               = touchpad();
}

Display* disp(void) {
    CALL_ONCE(OOP_CALL_CTOR(Display, &display););
    return &display;
}