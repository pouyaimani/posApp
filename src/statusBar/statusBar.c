#include "statusBar.h"
#include "sys/sys.h"
#include "timer.h"
#include "logger.h"
#include "display.h"
#include "myLvgl.h"
#include "utility/utility.h"
#include "font/myFont.h"
#include "wifi/wifi.h"
#include "cellular/cellular.h"
#include "assets.h"
#include "network/network.h"
#include "storage/storage.h"
#include "settings/settings.h"
#include "common.h"
#include "networkMgr/networkMgr.h"

#include <string.h>

#define CELL_REFRESH_INTERVAL_MS 5000U

static StatusBar*          __statusBar;
static Timer*              timer;
static StatusBarInfoMode_t infoMode = STBAR_INFO_DATE_TIME;
lv_obj_t*                  statusbar;
lv_obj_t*                  ldate;
lv_obj_t*                  ltime;
lv_obj_t*                  lday;
lv_obj_t*                  infoBox;
lv_obj_t*                  info;
lv_obj_t*                  cellularIcon;
lv_obj_t*                  routeIcon;
lv_obj_t*                  soundIcon;
lv_obj_t*                  batteryIcon;
lv_obj_t*                  operator;

static bool cellularRouteConnected = false;

static const char* cellularOperator = "NKN";

static void setIconIfChanged(lv_obj_t* img, const void* src,
                             const void** cache) {
    if (img == NULL || cache == NULL || src == NULL || *cache == src)
        return;

    lv_img_set_src(img, src);
    *cache = src;
}

static void setTextIfChanged(lv_obj_t* label, const char* txt) {
    if (label == NULL || txt == NULL)
        return;
    if (strcmp(lv_label_get_text(label), txt) == 0) {
        return;
    }

    LV_SET_TEXT(label, txt);
}

static void anim_y_cb(void* var, int32_t v) { lv_obj_set_y((lv_obj_t*)var, v); }

void dtScroll(lv_obj_t* label1, lv_obj_t* label2) {
    lv_anim_t a1, a2;
    int32_t   height = lv_obj_get_height(infoBox);

    lv_anim_init(&a1);
    lv_anim_set_var(&a1, label1);
    lv_anim_set_exec_cb(&a1, anim_y_cb);
    lv_anim_set_values(&a1, 0, -height);
    lv_anim_set_time(&a1, STBAR_SCROLL_TIME_MS);
    lv_anim_set_path_cb(&a1, lv_anim_path_ease_in_out);
    lv_anim_start(&a1);

    lv_anim_init(&a2);
    lv_anim_set_var(&a2, label2);
    lv_anim_set_exec_cb(&a2, anim_y_cb);
    lv_anim_set_values(&a2, height, 0);
    lv_anim_set_time(&a2, STBAR_SCROLL_TIME_MS);
    lv_anim_set_path_cb(&a2, lv_anim_path_ease_in_out);
    lv_anim_start(&a2);
}

static void updateDate() {
    DEFINE_STRING(dt, 24);
    DEFINE_STRING(day, 24);
    formatJalDateStr(dt, day, sizeof(dt));
    // formatDateTimeStr(dt, day, sizeof(dt));
    setTextIfChanged(ldate, dt);
    setTextIfChanged(lday, day);
}

static void updateTime() {
    DEFINE_STRING(dt, 24);
    formatTimeStr(dt, sizeof(dt));
    setTextIfChanged(ltime, dt);
}

static void updateBatteryIcon() {
    static const void* current = NULL;
    const void*        icon    = NULL;
    BatteryStat*       bat     = OOP_CALL(sys(), getBatteryStatus);
    if (bat == NULL)
        return;
    if (bat->isCharging) {
        icon = ICON_BAT_CHARGING;
    } else {
        switch (bat->level) {
        case DEV_BAT_LEV_LOW:
            icon = ICON_BAT_LEV_LOW;
            break;
        case DEV_BAT_LEV_1:
            icon = ICON_BAT_LEV_1;
            break;
        case DEV_BAT_LEV_2:
            icon = ICON_BAT_LEV_2;
            break;
        case DEV_BAT_LEV_3:
            icon = ICON_BAT_LEV_3;
            break;
        default:
            break;
        }
    }
    setIconIfChanged(batteryIcon, icon, &current);
}

static const void* getWifiRouteIcon(void) {
    if (network()->isInitializing() ||
        OOP_CALL(network(), getRoute) != NET_ROUTE_WIFI ||
        OOP_CALL(wifi(), getConnectStatus) != WIFI_CONNECT_SUCCEED)
        return ICON_WIFI_DISCONNECT;

    switch (OOP_CALL(wifi(), getSignalStrength)) {
    case WIFI_SIGNAL_STRENGTH_1:
        return ICON_WIFI_STRENGTH_1;
    case WIFI_SIGNAL_STRENGTH_2:
        return ICON_WIFI_STRENGTH_2;
    case WIFI_SIGNAL_STRENGTH_3:
        return ICON_WIFI_STRENGTH_3;
    case WIFI_SIGNAL_STRENGTH_0:
    default:
        /* Connected, but RSSI may be unknown. */
        return ICON_WIFI_STRENGTH_0;
    }
}

static void updateRouteIcon(void) {
    static const void* current = NULL;
    const void*        icon    = NULL;

    switch (settings()->terminal.netRoute) {
    case NET_ROUTE_WIFI:
        if (sys()->module.wifi)
            icon = getWifiRouteIcon();
        break;

    case NET_ROUTE_CELLULAR:
        icon = cellularRouteConnected ? ICON_CELL_ROUTE_ONLINE
                                      : ICON_CELL_ROUTE_OFFLINE;
        break;

    default:
        break;
    }

    if (icon == NULL) {
        LV_HIDE(routeIcon);
        return;
    }

    setIconIfChanged(routeIcon, icon, &current);
    LV_SHOW(routeIcon);
}

static void setCellularOperator(const char* imsi) {
    cellularOperator = "NKN";

    if (imsi == NULL || strlen(imsi) < 5)
        return;

    if (imsi[3] < '0' || imsi[3] > '9' || imsi[4] < '0' || imsi[4] > '9')
        return;

    uint8_t opType = (imsi[3] - '0') * 10 + (imsi[4] - '0');

    switch (opType) {

    case 11:
        cellularOperator = "MCI";
        break;

    case 35:
        cellularOperator = "MTN";
        break;

    case 20:
        cellularOperator = "RTL";
        break;

    case 8:
        cellularOperator = "STL";
        break;

    default:
        break;
    }
}

/* The inspection cache is per SIM slot and survives closeModule().
 * Read it without opening or reconfiguring the modem. */
static bool updateInspectedOperator(Cellular* cel, SimCardSlot slot) {
    CellSimInspection_t inspection = {0};

    if (!cel->getSimInspection(slot, &inspection))
        return false;

    if (inspection.detected && inspection.infoValid)
        setCellularOperator(inspection.info.imsi);
    else
        setCellularOperator(NULL);

    return true;
}

/* The active SIM cache is valid only for the verified active slot. */
static void updateActiveOperator(Cellular* cel, SimCardSlot slot) {
    CellSimInfo info = {0};
    SimCardSlot activeSlot;

    if (cel->getActiveSlot(&activeSlot) == CELL_ERR_OK && activeSlot == slot &&
        cel->getCachedSimInfo(&info) == CELL_ERR_OK && info.imsi[0] != '\0') {

        setCellularOperator(info.imsi);
        return;
    }

    /* Fall back to the last inspection if current SIM info is unavailable. */
    updateInspectedOperator(cel, slot);
}

static const void* getCellularSignalIcon(Cellular* cel) {
    switch (OOP_CALL(cel, getSignalStrength)) {
    case CELL_SIGNAL_STRENGTH_0:
        return ICON_CELL_STRENGTH_0;
    case CELL_SIGNAL_STRENGTH_1:
        return ICON_CELL_STRENGTH_1;
    case CELL_SIGNAL_STRENGTH_2:
        return ICON_CELL_STRENGTH_2;
    case CELL_SIGNAL_STRENGTH_3:
        return ICON_CELL_STRENGTH_3;
    default:
        return ICON_CELL_DISCONNECT;
    }
}

static void updateCellularStatus(void) {
    static const void* current       = NULL;
    static uint32_t    lastRefresh   = 0;
    static bool        firstRefresh  = true;
    static NetRoute_t  previousRoute = NET_ROUTE_INVALID;
    static SimCardSlot previousSlot  = SIM_SLOT_ALL;

    NetRoute_t  route = settings()->terminal.netRoute;
    SimCardSlot slot  = (SimCardSlot)settings()->terminal.preferredSimSlot;
    const bool  cellularSelected = route == NET_ROUTE_CELLULAR;

    /* Never reuse a connection result for a different route or SIM. */
    if (route != previousRoute || slot != previousSlot) {
        cellularRouteConnected = false;
        firstRefresh           = true;

        if (previousSlot != SIM_SLOT_ALL && slot != previousSlot) {
            setCellularOperator(NULL);
            setIconIfChanged(cellularIcon, ICON_CELL_DISCONNECT, &current);
        }

        previousRoute = route;
        previousSlot  = slot;
    }

    if (current == NULL)
        setIconIfChanged(cellularIcon, ICON_CELL_DISCONNECT, &current);

    if (!sys()->module.gprs || (slot != SIM_SLOT_1 && slot != SIM_SLOT_2) ||
        (slot == SIM_SLOT_2 && DEV_SIM_SLOT_NUM < 2)) {

        cellularRouteConnected = false;
        firstRefresh           = true;
        setCellularOperator(NULL);
        setTextIfChanged(operator, cellularOperator);
        setIconIfChanged(cellularIcon, ICON_CELL_DISCONNECT, &current);
        return;
    }

    Cellular* cel = cellular();
    Network*  net = network();

    if (!cellularSelected || net->getInitStatus() != NET_INIT_SUCCESS)
        cellularRouteConnected = false;

    /* Do not query hardware while another operation owns the modem. */
    if (net->isInitializing() || networkMgr()->isBusy() || cel->isBusy()) {
        firstRefresh = true;
        setTextIfChanged(operator, cellularOperator);
        return;
    }

    /* Wi-Fi initialization closes the modem and invalidates active SIM
     * information, but does not invalidate the per-slot inspection cache. */
    if (cel->getOpenStatus() != CELL_OPEN_SUCCESS) {
        cellularRouteConnected = false;
        firstRefresh           = true;

        if (!updateInspectedOperator(cel, slot))
            setCellularOperator(NULL);

        setTextIfChanged(operator, cellularOperator);
        setIconIfChanged(cellularIcon, ICON_CELL_DISCONNECT, &current);
        return;
    }

    /* SIM, PPP and RSSI queries share one polling interval. */
    uint32_t now = GET_TICK();

    if (!firstRefresh &&
        (uint32_t)(now - lastRefresh) < CELL_REFRESH_INTERVAL_MS) {
        setTextIfChanged(operator, cellularOperator);
        return;
    }

    lastRefresh  = now;
    firstRefresh = false;

    SimCardSlot activeSlot;
    if (cel->getActiveSlot(&activeSlot) != CELL_ERR_OK || activeSlot != slot) {
        cellularRouteConnected = false;
        updateInspectedOperator(cel, slot);
        setTextIfChanged(operator, cellularOperator);
        setIconIfChanged(cellularIcon, ICON_CELL_DISCONNECT, &current);
        return;
    }

    SimStatus_t simStatus = cel->getActiveSimStatus();

    if (simStatus != SIM_STATUS_OK) {
        cellularRouteConnected = false;

        /* A confirmed absent SIM overrides previously cached identity.
         * Unknown/error status alone is not proof of SIM removal. */
        if (simStatus == SIM_STATUS_NOT_PRESENT)
            setCellularOperator(NULL);

        setTextIfChanged(operator, cellularOperator);
        setIconIfChanged(cellularIcon, ICON_CELL_DISCONNECT, &current);
        return;
    }

    updateActiveOperator(cel, slot);
    setTextIfChanged(operator, cellularOperator);

    cellularRouteConnected = cellularSelected &&
                             net->getInitStatus() == NET_INIT_SUCCESS &&
                             OOP_CALL(net, getRoute) == NET_ROUTE_CELLULAR &&
                             OOP_CALL(cel, getPPPstatus) == CELL_PPP_SUCCESS;

    setIconIfChanged(cellularIcon, getCellularSignalIcon(cel), &current);
}

static void showDateTime() {
    static uint8_t cnt = 0;
    cnt++;
    if (cnt == 5) {
        dtScroll(ldate, lday);
    } else if (cnt == 10) {
        dtScroll(lday, ltime);
    } else if (cnt == 15) {
        dtScroll(ltime, ldate);
        cnt = 0;
    }
}

static void updateVolume() {
    static const void* current = NULL;
    if (settings()->terminal.devVolume > 0) {
        setIconIfChanged(soundIcon, ICON_SOUND_ON, &current);
    } else {
        setIconIfChanged(soundIcon, ICON_SOUND_OFF, &current);
    }
}

static void update() {
    updateDate();
    updateTime();
    updateBatteryIcon();
    updateCellularStatus();
    updateRouteIcon();
    updateVolume();
    if (infoMode == STBAR_INFO_DATE_TIME) {
        showDateTime();
    }
}

static void enDateTimeMode() {
    infoMode = STBAR_INFO_DATE_TIME;
    LV_SHOW(ldate);
    LV_SHOW(ltime);
    LV_SHOW(lday);
    LV_HIDE(info);
    update();
}

static void setInfo(const char* data) {
    infoMode = STBAR_INFO;
    LV_SET_TEXT(info, data);
    LV_HIDE(ldate);
    LV_HIDE(ltime);
    LV_HIDE(lday);
    LV_SHOW(info);
}

static void setSoundVolume(int volume) {
    switch (volume) {
    case 0:
        lv_img_set_src(soundIcon, ICON_SOUND_VOLUME_0);
        break;
    case 1:
        lv_img_set_src(soundIcon, ICON_SOUND_VOLUME_1);
        break;
    case 2:
        lv_img_set_src(soundIcon, ICON_SOUND_VOLUME_2);
        break;
    case 3:
        lv_img_set_src(soundIcon, ICON_SOUND_VOLUME_3);
        break;
    default:
        break;
    }
}

/* --------------------------------------------------------------------------
 * UI-only helpers. All sizing and positioning is owned by the status bar.
 * The caller only needs to create disp()->statusbar and call statusBar().
 * -------------------------------------------------------------------------- */

static lv_obj_t* dividerLine;

static void uiStyleBase(lv_obj_t* obj) {
    lv_obj_set_style_border_width(obj, 0, 0);
    lv_obj_set_style_shadow_width(obj, 0, 0);
    lv_obj_set_style_pad_all(obj, 0, 0);
    lv_obj_clear_flag(obj, LV_OBJ_FLAG_SCROLLABLE);
}

static void uiStyleLabel(lv_obj_t* label, lv_text_align_t align) {
    uiStyleBase(label);
    lv_obj_set_style_bg_opa(label, LV_OPA_TRANSP, 0);
    LV_SET_TEXT_FONT(label, FONT_16);
    lv_obj_set_style_text_color(label, lv_color_hex(STBAR_TEXT_COLOR), 0);
    lv_obj_set_style_text_align(label, align, 0);
}

static void uiStyleIcon(lv_obj_t* img) {
    lv_obj_clear_flag(img, LV_OBJ_FLAG_SCROLLABLE);
#if STBAR_RECOLOR_ICONS
    lv_obj_set_style_img_recolor(img, lv_color_hex(STBAR_ICON_COLOR), 0);
    lv_obj_set_style_img_recolor_opa(img, LV_OPA_COVER, 0);
#endif
}

/* The caller owns the root object; status bar owns its geometry. */
static void uiConfigureRoot(void) {
    lv_obj_t* root = disp()->statusbar;
    uiStyleBase(root);
    lv_obj_set_style_bg_color(root, lv_color_hex(STBAR_ROOT_BG), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_100, 0);
    lv_obj_set_style_radius(root, 5, 0);
    lv_obj_set_size(root, lv_pct(100), STBAR_HEIGHT);
    // lv_obj_align(root, LV_ALIGN_TOP_MID, 0, 0);
    lv_obj_update_layout(root);
}

/* Decorative divider only: never changes the legacy element arrangement. */
static void uiLayoutDivider(void) {
    if (dividerLine == NULL)
        return;
    lv_obj_t*  root  = disp()->statusbar;
    lv_coord_t w     = lv_obj_get_width(root);
    lv_coord_t lineW = w - 2 * STBAR_DIVIDER_MARGIN_X;
    if (lineW < 1)
        lineW = 1;
    lv_obj_set_size(dividerLine, lineW, STBAR_DIVIDER_THICKNESS);
    lv_obj_align(dividerLine, LV_ALIGN_BOTTOM_MID, 0,
                 STBAR_DIVIDER_BOTTOM_OFFSET);
    // lv_obj_move_background(dividerLine);
}

static void uiRootEvent(lv_event_t* e) {
    if (lv_event_get_code(e) == LV_EVENT_SIZE_CHANGED)
        uiLayoutDivider();
}

static void uiCreateDivider(void) {
    dividerLine = lv_obj_create(disp()->statusbar);
    uiStyleBase(dividerLine);
    lv_obj_set_style_bg_color(dividerLine, lv_color_hex(STBAR_DIVIDER_COLOR),
                              0);
    lv_obj_set_style_bg_opa(dividerLine, LV_OPA_50, 0);
    lv_obj_set_style_radius(dividerLine, STBAR_DIVIDER_RADIUS, 0);
    lv_obj_clear_flag(dividerLine, LV_OBJ_FLAG_CLICKABLE);
    uiLayoutDivider();
    lv_obj_add_event_cb(disp()->statusbar, uiRootEvent, LV_EVENT_SIZE_CHANGED,
                        NULL);
}

static lv_obj_t* uiCreateScrollLabel(lv_obj_t* parent) {
    lv_obj_t* label = lv_label_create(parent);
    lv_obj_set_size(label, lv_pct(100), lv_pct(100));
    lv_obj_align(label, LV_ALIGN_TOP_MID, 0, 0);
    uiStyleLabel(label, LV_TEXT_ALIGN_CENTER);
    return label;
}

static void uiCreateDateTime(void) {
    infoBox = lv_obj_create(disp()->statusbar);
    lv_obj_set_size(infoBox, lv_pct(STBAR_INFO_WIDTH_PCT),
                    lv_pct(STBAR_INFO_HEIGHT_PCT));
    lv_obj_align(infoBox, LV_ALIGN_CENTER, 0, STBAR_INFO_OFFSET_Y);
    uiStyleBase(infoBox);
    lv_obj_set_style_bg_opa(infoBox, LV_OPA_TRANSP, 0);
    lv_obj_set_style_clip_corner(infoBox, true, 0);
    lv_obj_update_layout(infoBox);

    lv_coord_t height = lv_obj_get_height(infoBox);
    ltime             = uiCreateScrollLabel(infoBox);
    ldate             = uiCreateScrollLabel(infoBox);
    lday              = uiCreateScrollLabel(infoBox);
    info              = uiCreateScrollLabel(infoBox);

    lv_obj_set_y(ltime, height);
    lv_obj_set_y(lday, -height);
    LV_HIDE(info);
}

static lv_obj_t* uiCreateImage(lv_align_t align, lv_coord_t x, lv_coord_t y) {
    lv_obj_t* img = lv_img_create(disp()->statusbar);
    uiStyleIcon(img);
    lv_obj_align(img, align, x, y);
    return img;
}

/* Legacy order and alignment values are retained exactly. */
static void uiCreateIndicators(void) {
    batteryIcon =
        uiCreateImage(LV_ALIGN_RIGHT_MID, STBAR_BATTERY_X, STBAR_BATTERY_Y);
    routeIcon = uiCreateImage(LV_ALIGN_RIGHT_MID, STBAR_WIFI_X, STBAR_WIFI_Y);
    soundIcon = uiCreateImage(LV_ALIGN_RIGHT_MID, STBAR_SOUND_X, STBAR_SOUND_Y);

    operator = lv_label_create(disp()->statusbar);
    lv_obj_set_size(operator, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    uiStyleLabel(operator, LV_TEXT_ALIGN_LEFT);
    lv_obj_align(operator, LV_ALIGN_LEFT_MID, STBAR_OPERATOR_X,
                 STBAR_OPERATOR_Y);
    LV_SET_TEXT(operator, "NKN");

    cellularIcon = uiCreateImage(LV_ALIGN_LEFT_MID, STBAR_CELL_X, STBAR_CELL_Y);
}

static void uiCreate(void) {
    uiConfigureRoot();
    uiCreateDivider();
    uiCreateDateTime();
    uiCreateIndicators();
}

OOP_CTOR(StatusBar) {
    uiCreate();

    __statusBar->setInfo             = setInfo;
    __statusBar->enDateTimeMode      = enDateTimeMode;
    __statusBar->setSoundVolume      = setSoundVolume;
    __statusBar->updateVolume        = updateVolume;
    __statusBar->setCellularOperator = setCellularOperator;
    enDateTimeMode();

    timer = TIMER_CREATE(update, SECS(2), false);
    if (timer != NULL)
        TIMER_START(timer);
}

StatusBar* statusBar() {
    CALL_ONCE(__statusBar = (StatusBar*)MEM_ALLOC(sizeof(StatusBar));
              OOP_CALL_CTOR(StatusBar, __statusBar););
    return __statusBar;
}
