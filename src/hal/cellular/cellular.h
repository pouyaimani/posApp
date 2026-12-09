#ifndef CELLULAR_H_
#define CELLULAR_H_

#include "oop.h"
#include <stdint.h>
#include "celEvent.h"
#include "error.h"

typedef enum CellSigStrength_t {
    CELL_SIGNAL_STRENGTH_0,
    CELL_SIGNAL_STRENGTH_1,
    CELL_SIGNAL_STRENGTH_2,
    CELL_SIGNAL_STRENGTH_3,
    CELL_SIGNAL_STRENGTH_INVALID
} CellSigStrength_t;

typedef enum {

    CELL_OPEN_REASON_NONE = 0,
    CELL_OPEN_REASON_SIM_DETECT_TIMEOUT,
    CELL_OPEN_REASON_MODULE_TIMEOUT

} CellOpenReason_t;

typedef enum CellNeyType_t {
    CELL_NET_TYPE_2G,
    CELL_NET_TYPE_3G,
    CELL_NET_TYPE_4G,
    CELL_NET_TYPE_INVALID
} CellNeyType_t;

typedef enum {
    SIM_STATUS_UNKNOWN = 0,
    SIM_STATUS_OK,
    SIM_STATUS_NOT_PRESENT,
    SIM_STATUS_ERR
} SimStatus_t;

OOP_CLASS(CellSimInfo) {
    char iccId[32 + 1];
    char imsi[32 + 1];
};

typedef enum SimCardSlot {
    SIM_SLOT_1,
    SIM_SLOT_2,
    SIM_SLOT_3,
    SIM_SLOT_ALL
} SimCardSlot;

typedef enum {
    CELL_SIM_SWITCH_IDLE,
    CELL_SIM_SWITCH_PENDING,
    CELL_SIM_SWITCH_SUCCESS,
    CELL_SIM_SWITCH_FAILURE,
    CELL_SIM_SWITCH_TIMEOUT
} CellSimSwitchStatus_t;

typedef enum {
    CELL_OPEN_IDLE = 0,
    CELL_OPEN_PENDING,
    CELL_OPEN_SUCCESS,
    CELL_OPEN_TIMEOUT
} CellOpenStatus_t;

typedef struct {
    SimCardSlot slot;
    bool        detected;
    bool        infoValid;
    CellSimInfo info;
} CellSimInspection_t;

OOP_DECLARE_CLASS(Cellular)

OOP_VTABLE(Cellular) {
    OOP_IMETHOD(CellErr_t, Cellular, init);
    OOP_IMETHOD(CellErr_t, Cellular, open);
    OOP_IMETHOD(CellErr_t, Cellular, close);
    OOP_IMETHOD(CellSigStrength_t, Cellular, getSignalStrength);
    OOP_IMETHOD(CellPPPStatus_t, Cellular, getPPPstatus);
    OOP_IMETHOD(CellErr_t, Cellular, startPPPlogin, const char*, const char*,
                const char*, const char*);
    OOP_IMETHOD(CellErr_t, Cellular, ussdInit);
    OOP_IMETHOD(CellErr_t, Cellular, ussdSend, char*, uint8_t);
    OOP_IMETHOD(CellErr_t, Cellular, ussdRec, char*, size_t);
    OOP_IMETHOD(CellErr_t, Cellular, ussdStop);
    OOP_IMETHOD(CellErr_t, Cellular, ussdGetCharset, char*, uint32_t);
    OOP_IMETHOD(CellErr_t, Cellular, ussdSetCharset, char*);
    OOP_IMETHOD(CellNeyType_t, Cellular, getNetType);
    OOP_IMETHOD(CellErr_t, Cellular, getSimInfo, CellSimInfo*);
    OOP_IMETHOD(CellErr_t, Cellular, selectSim, SimCardSlot slot);
    OOP_IMETHOD(SimStatus_t, Cellular, getSimStatus, SimCardSlot);
    OOP_IMETHOD(CellErr_t, Cellular, getActiveSlot, SimCardSlot * slot);
    OOP_IMETHOD(int8_t, Cellular, getImei, char*, size_t size);
};

OOP_CLASS(Cellular) {
    OOP_IMPLEMENTS(Cellular);
    OOP_METHOD(CellErr_t, startPPPlogin, const char*, const char*, const char*,
               const char*);
    OOP_METHOD(SimStatus_t, getActiveSimStatus);
    OOP_METHOD(bool, isPPPLoginInProgress);
    OOP_METHOD(CellErr_t, selectSim, SimCardSlot);

    OOP_METHOD(CellSimSwitchStatus_t, getSimSwitchStatus);

    OOP_METHOD(bool, isSimSwitchInProgress);

    OOP_METHOD(CellErr_t, getActiveSlot, SimCardSlot*);
    OOP_METHOD(CellErr_t, refreshActiveSlot, SimCardSlot*);
    OOP_METHOD(void, invalidateActiveSlot);

    OOP_METHOD(CellErr_t, startOpen);
    OOP_METHOD(CellOpenStatus_t, getOpenStatus);
    OOP_METHOD(bool, isOpening);
    OOP_METHOD(CellErr_t, recoverModule);

    OOP_METHOD(CellErr_t, closeModule);

    OOP_METHOD(CellErr_t, prepareSim, SimCardSlot);

    OOP_METHOD(bool, isBusy);

    OOP_METHOD(CellErr_t, refreshSimInfo);
    OOP_METHOD(CellErr_t, getCachedSimInfo, CellSimInfo*);

    OOP_METHOD(int8_t, refreshImei);
    OOP_METHOD(int8_t, getCachedImei, char*, size_t);

    OOP_METHOD(void, cacheSimInspection, SimCardSlot, bool);

    OOP_METHOD(bool, getSimInspection, SimCardSlot, CellSimInspection_t*);

    OOP_METHOD(CellOpenReason_t, getOpenReason);

    CellSimInfo simInfo;
};

OOP_CTOR(Cellular);

Cellular* cellular();

#endif
