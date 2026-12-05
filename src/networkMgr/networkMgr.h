#ifndef NETWORK_MGR_H_
#define NETWORK_MGR_H_

#include <stdbool.h>

#include "oop.h"
#include "wifi/wifi.h"
#include "eventAll.h"
#include "cellular/cellular.h"

typedef enum {
    NET_MGR_SCAN_PENDING = 0,
    NET_MGR_SCAN_READY,
    NET_MGR_SCAN_INIT_FAILED,
    NET_MGR_SCAN_FAILED
} NetMgrScanResult_t;

typedef enum {
    NET_MGR_CONN_PENDING = 0,
    NET_MGR_CONN_SUCCESS,
    NET_MGR_CONN_FAILED,
    NET_MGR_CONN_BUSY,
    NET_MGR_CONN_IGNORED
} NetMgrConnResult_t;

typedef void (*NetMgrCellDoneCb)(NetMgrConnResult_t result,
                                 const CellSimInfo* simInfo);

OOP_DECLARE_CLASS(NetworkMgr)

OOP_CLASS(NetworkMgr) {

    OOP_METHOD(NetMgrScanResult_t, startWifiScan);

    /* WiFi operations */
    OOP_METHOD(NetMgrConnResult_t, connectWifi, const WifiApInfo_t*,
               const char*);

    OOP_METHOD(NetMgrConnResult_t, handleWifiEvent, const WifiEvent*);

    /* Cellular operations */
    OOP_METHOD(NetMgrConnResult_t, connectCellular, SimCardSlot,
               NetMgrCellDoneCb);

    OOP_METHOD(bool, handleCellEvent, const CellEvent*);

    /* Common operation management */
    OOP_METHOD(bool, isBusy);
};

OOP_CTOR(NetworkMgr);

NetworkMgr* networkMgr(void);

#endif