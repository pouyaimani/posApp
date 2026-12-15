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
    NET_MGR_SCAN_FAILED,
} NetMgrScanResult_t;

typedef enum {
    NET_MGR_CONN_PENDING = 0,
    NET_MGR_CONN_SUCCESS,
    NET_MGR_CONN_FAILED,
    NET_MGR_CONN_BUSY,
    NET_MGR_CONN_IGNORED,
    NET_MGR_CONN_TIMEOUT,
} NetMgrConnResult_t;

typedef enum {
    NET_MGR_NOT_READY = 0,
    NET_MGR_READY,
    NET_MGR_BUSY,
    NET_MGR_UNSUPPORTED
} NetMgrReadiness_t;

typedef enum {
    NET_MGR_SIM_PENDING = 0,
    NET_MGR_SIM_DETECTED,
    NET_MGR_SIM_UNKNOWN,
    NET_MGR_SIM_FAILED,
    NET_MGR_SIM_BUSY
} NetMgrSimResult_t;

typedef void (*NetMgrSimDoneCb)(NetMgrSimResult_t result);

typedef void (*NetMgrCellDoneCb)(NetMgrConnResult_t result,
                                 const CellSimInfo* simInfo);

typedef void (*NetMgrSimProgressCb)(SimCardSlot slot);

typedef void (*NetMgrWifiDoneCb)(NetMgrConnResult_t result);

OOP_DECLARE_CLASS(NetworkMgr)

OOP_CLASS(NetworkMgr) {

    OOP_METHOD(NetMgrScanResult_t, startWifiScan);

    /* WiFi operations */
    OOP_METHOD(NetMgrConnResult_t, connectWifi, const WifiApInfo_t*,
               const char*, NetMgrWifiDoneCb);

    OOP_METHOD(NetMgrConnResult_t, handleWifiEvent, const WifiEvent*);

    /* Cellular operations */
    OOP_METHOD(NetMgrConnResult_t, connectCellular, SimCardSlot,
               NetMgrCellDoneCb);

    OOP_METHOD(bool, handleCellEvent, const CellEvent*);

    /* Common operation management */
    OOP_METHOD(bool, isBusy);

    OOP_METHOD(NetMgrConnResult_t, maintainCellular, NetMgrCellDoneCb);

    OOP_METHOD(NetMgrReadiness_t, checkReadiness);

    OOP_METHOD(NetMgrSimResult_t, inspectSim, SimCardSlot, NetMgrSimDoneCb);

    OOP_METHOD(NetMgrConnResult_t, connectCellularAuto, NetMgrCellDoneCb cb,
               NetMgrSimProgressCb progressCb);

    OOP_METHOD(NetMgrSimResult_t, inspectSimAuto, NetMgrSimDoneCb cb,
               NetMgrSimProgressCb progressCb);
};

OOP_CTOR(NetworkMgr);

NetworkMgr* networkMgr(void);

#endif