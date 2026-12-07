#ifndef WIFI_H_
#define WIFI_H_

#include "oop.h"
#include <stdbool.h>
#include <stdint.h>
#include "dcfg.h"
#include "wifiEvent.h"
#include "common.h"
#include "error.h"
#include "len.h"

#ifndef LEN_WIFI_AP_LIST
#error Wifi AP info list size is undefined.
#endif

#define WIFI_PASS_SIZE 32

typedef enum WifiSigStrenght_t {
    WIFI_SIGNAL_STRENGTH_0,
    WIFI_SIGNAL_STRENGTH_1,
    WIFI_SIGNAL_STRENGTH_2,
    WIFI_SIGNAL_STRENGTH_3,
    WIFI_SIGNAL_DISCONNECT
} WifiSigStrength_t;

typedef struct WifiApInfo_t {
    char     essid[64];
    uint32_t secMode;
    char     mac[18];
    int      idx;
} WifiApInfo_t;

typedef struct WifiApList_t {
    WifiApInfo_t list[LEN_WIFI_AP_LIST];
    uint16_t     size;
} WifiApList_t;

OOP_DECLARE_CLASS(Wifi)

OOP_VTABLE(Wifi) {
    OOP_IMETHOD(WifiErr_t, Wifi, init);
    OOP_IMETHOD(WifiErr_t, Wifi, open);
    OOP_IMETHOD(WifiErr_t, Wifi, close);
    OOP_IMETHOD(WifiErr_t, Wifi, hconnect, WifiApInfo_t*, char*);
    OOP_IMETHOD(WifiErr_t, Wifi, hdisconnect);
    OOP_IMETHOD(WifiErr_t, Wifi, hstartScan);
    OOP_IMETHOD(WifiScanSt_t, Wifi, hgetScanStatus);
    OOP_IMETHOD(WifiConnectSt_t, Wifi, getConnectStatus);
    OOP_IMETHOD(WifiSigStrength_t, Wifi, getSignalStrength);
    OOP_IMETHOD(bool, Wifi, isDisconnected);
};

OOP_CLASS(Wifi) {
    OOP_IMPLEMENTS(Wifi);
    OOP_METHOD(WifiErr_t, startScan);
    OOP_METHOD(WifiErr_t, scanInBg);
    WifiSigStrength_t signalStrength;
    OOP_METHOD(WifiApList_t*, getApList);
    OOP_METHOD(WifiErr_t, connect, WifiApInfo_t*, char*);
    OOP_METHOD(WifiErr_t, disconnect);
    WifiApList_t apList;
    WifiScanSt_t scanSt;
    bool         onUserSelection;

    OOP_METHOD(bool, isBusy);
    OOP_METHOD(WifiErr_t, closeModule);
    OOP_METHOD(WifiErr_t, recoverModule);
    OOP_METHOD(uint32_t, getEventGeneration);
};

OOP_CTOR(Wifi);

Wifi* wifi(void);

#define WIFI_INIT()       OOP_CALL(wifi(), init)
#define WIFI_START_SCAN() wifi()->startScan()

#endif