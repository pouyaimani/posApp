#ifndef ASSETS_H_
#define ASSETS_H_

void* getImgAddr(const char* name);

#define ICON_IDLE_MAIN getImgAddr("img_pNovin")

#define ICON_MENU getImgAddr("img_menu")

#define ICON_SWIPE_CARD getImgAddr("img_swipeCard")

#define ICON_BAT_LEV_LOW  getImgAddr("img_bat_empty")
#define ICON_BAT_LEV_1    getImgAddr("img_bat_lev1")
#define ICON_BAT_LEV_2    getImgAddr("img_bat_lev2")
#define ICON_BAT_LEV_3    getImgAddr("img_bat_full")
#define ICON_BAT_CHARGING getImgAddr("img_bat_charging")

#define ICON_SOUND_VOLUME_0 getImgAddr("img_sound_0")
#define ICON_SOUND_VOLUME_1 getImgAddr("img_sound_1")
#define ICON_SOUND_VOLUME_2 getImgAddr("img_sound_2")
#define ICON_SOUND_VOLUME_3 getImgAddr("img_sound_3")

#define ICON_WIFI_STRENGTH_0 getImgAddr("img_wifi_weak")
#define ICON_WIFI_STRENGTH_1 getImgAddr("img_wifi_1")
#define ICON_WIFI_STRENGTH_2 getImgAddr("img_wifi_2")
#define ICON_WIFI_STRENGTH_3 getImgAddr("img_wifi_3")
#define ICON_WIFI_DISCONNECT getImgAddr("img_wifi_no")

#define ICON_CELL_STRENGTH_0 getImgAddr("img_cell_0")
#define ICON_CELL_STRENGTH_1 getImgAddr("img_cell_1")
#define ICON_CELL_STRENGTH_2 getImgAddr("img_cell_2")
#define ICON_CELL_STRENGTH_3 getImgAddr("img_cell_3")
#define ICON_CELL_DISCONNECT getImgAddr("img_cell_diss")

#define ICON_SOUND_ON  getImgAddr("img_sound_on")
#define ICON_SOUND_OFF getImgAddr("img_sound_off")

#define ICON_SHAPARAK getImgAddr("img_shaparak")
#define ICON_BANK_REC getImgAddr("img_bankRecIcon")

#define ICON_CALENDAR  getImgAddr("img_calander")
#define ICON_CLOCK     getImgAddr("img_clock")
#define ICON_BANK      getImgAddr("img_bank")
#define ICON_DOC1      getImgAddr("img_doc1")
#define ICON_DOC2      getImgAddr("img_doc2")
#define ICON_MAGCARD   getImgAddr("img_magCard")
#define ICON_SUCCEED   getImgAddr("img_succeed")
#define ICON_FAILED    getImgAddr("img_failed")
#define ICON_TERMINAL  getImgAddr("img_terminal")
#define ICON_EOP       getImgAddr("img_eop")
#define ICON_TAP_PHONE getImgAddr("img_tap_phone")

#define IMG_SPLASH getImgAddr("img_splash")

#define ICON_CELL_ROUTE_OFFLINE getImgAddr("img_net_route_off")
#define ICON_CELL_ROUTE_ONLINE  getImgAddr("img_net_route_on")

#endif