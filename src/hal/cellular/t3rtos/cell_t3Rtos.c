#include "cell_t3Rtos.h"

#ifdef DEVICE_TRENDITT3RTOS

#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "sdkCellular.h"
#include "logger.h"

/******************** SDK error handling ********************/

static CellErr_t translateSdkErr(int err) {

    switch (err) {

    case SDK_CELLULAR_OK:
        return CELL_ERR_OK;

    case SDK_CELLULAR_ERR_SIM:
        return CELL_ERR_SIM_ERROR;

    default:
        return CELL_ERR_OTHER;
    }
}

/*
 * Log the raw SDK result before translating it
 * into a platform-independent cellular error.
 */
static CellErr_t traceSdkResult(const char* operation, int ret) {

    CellErr_t err = translateSdkErr(ret);

    if (ret == SDK_CELLULAR_OK) {

        LOG_CELL("T3 Cellular: %s succeeded, ret=%d", operation, ret);

    } else {

        LOG_ERROR("T3 Cellular: %s failed, ret=%d, err=%d", operation, ret,
                  (int)err);
    }

    return err;
}

/******************** Module lifecycle ********************/

static CellErr_t close(Cellular* self) {
    VAR_UNUSED(self);

    LOG_CELL("T3 Cellular: closing module");

    return traceSdkResult("sdkCellularClose", sdkCellularClose());
}

static CellErr_t open(Cellular* self) {
    VAR_UNUSED(self);

    LOG_CELL("T3 Cellular: sdkCellularOpen BEGIN");

    int ret = sdkCellularOpen(NULL);

    LOG_CELL("T3 Cellular: sdkCellularOpen END, ret=%d", ret);

    return traceSdkResult("sdkCellularOpen", ret);
}

static CellErr_t init(Cellular* self) {

    LOG_CELL("T3 Cellular: initializing module");

    return open(self);
}

/******************** Module information ********************/

static int8_t getImei(Cellular* self, char* imei, size_t size) {
    VAR_UNUSED(self);

    LOG_CELL("T3 Cellular: retrieving IMEI");

    if (imei == NULL || size == 0) {

        LOG_ERROR("T3 Cellular: getImei invalid output buffer");

        return ERR_NOK;
    }

    imei[0] = '\0';

    ModuleInfo moduleInfo = {0};

    int ret = sdkCellularGetModuleInfo(&moduleInfo);

    if (ret != SDK_CELLULAR_OK) {

        LOG_ERROR("T3 Cellular: sdkCellularGetModuleInfo "
                  "failed, ret=%d",
                  ret);

        return ERR_NOK;
    }

    int len = snprintf(imei, size, "%.*s", (int)sizeof(moduleInfo.mImei),
                       moduleInfo.mImei);

    if (len < 0 || (size_t)len >= size) {

        LOG_ERROR("T3 Cellular: IMEI formatting failed, "
                  "len=%d, capacity=%u",
                  len, (unsigned)size);

        return ERR_NOK;
    }

    LOG_CELL("T3 Cellular: IMEI retrieved successfully");

    return ERR_OK;
}

/******************** Signal strength ********************/

static CellSigStrength_t getSignalStrength(Cellular* self) {
    VAR_UNUSED(self);

    static bool firstCheck = true;

    static CellSigStrength_t previousStrength = CELL_SIGNAL_STRENGTH_INVALID;

    static int previousRet = SDK_CELLULAR_OK;

    uint8_t sig = 0;

    int ret = sdkCellularGetSignal(&sig);

    CellSigStrength_t strength = CELL_SIGNAL_STRENGTH_INVALID;

    if (ret == SDK_CELLULAR_OK && sig <= 32) {

        if (sig < 5) {
            strength = CELL_SIGNAL_STRENGTH_0;

        } else if (sig < 10) {
            strength = CELL_SIGNAL_STRENGTH_1;

        } else if (sig < 15) {
            strength = CELL_SIGNAL_STRENGTH_2;

        } else {
            strength = CELL_SIGNAL_STRENGTH_3;
        }
    }

    /*
     * Signal strength may be polled frequently.
     * Log only when the mapped strength or SDK result changes.
     */
    if (firstCheck || strength != previousStrength || ret != previousRet) {

        if (ret != SDK_CELLULAR_OK) {

            LOG_ERROR("T3 Cellular: getSignal failed, ret=%d", ret);

        } else if (strength == CELL_SIGNAL_STRENGTH_INVALID) {

            LOG_CELL("T3 Cellular: invalid signal value=%u", (unsigned)sig);

        } else {

            LOG_CELL("T3 Cellular: signal changed, "
                     "raw=%u, previous=%d, current=%d",
                     (unsigned)sig, (int)previousStrength, (int)strength);
        }

        previousStrength = strength;
        previousRet      = ret;
        firstCheck       = false;
    }

    return strength;
}

/******************** SIM information ********************/

static CellErr_t getSimInfo(Cellular* self, CellSimInfo* sinfo) {
    VAR_UNUSED(self);

    LOG_CELL("T3 Cellular: retrieving SIM information");

    if (sinfo == NULL) {

        LOG_ERROR("T3 Cellular: getSimInfo null output");

        return CELL_ERR_OTHER;
    }

    memset(sinfo, 0, sizeof(*sinfo));

    SimInfo info = {0};

    int ret = sdkCellularGetSimInfo(&info);

    if (ret != SDK_CELLULAR_OK) {

        return traceSdkResult("sdkCellularGetSimInfo", ret);
    }

    int iccLen = snprintf(sinfo->iccId, sizeof(sinfo->iccId), "%.*s",
                          (int)sizeof(info.mIccid), info.mIccid);

    int imsiLen = snprintf(sinfo->imsi, sizeof(sinfo->imsi), "%.*s",
                           (int)sizeof(info.mImsi), info.mImsi);

    if (iccLen < 0 || imsiLen < 0 || (size_t)iccLen >= sizeof(sinfo->iccId) ||
        (size_t)imsiLen >= sizeof(sinfo->imsi)) {

        LOG_ERROR("T3 Cellular: SIM information formatting "
                  "failed, iccLen=%d, imsiLen=%d",
                  iccLen, imsiLen);

        memset(sinfo, 0, sizeof(*sinfo));

        return CELL_ERR_OTHER;
    }

    LOG_CELL("T3 Cellular: SIM information retrieved");

    return CELL_ERR_OK;
}

/******************** PPP connection ********************/

static const char* pppStatusName(CellPPPStatus_t status) {

    switch (status) {

    case CELL_PPP_INIT:
        return "INIT";

    case CELL_PPP_DIALING:
        return "DIALING";

    case CELL_PPP_READY:
        return "READY";

    case CELL_PPP_SUCCESS:
        return "SUCCESS";

    case CELL_PPP_FAILURE:
        return "FAILURE";

    case CELL_PPP_INVALID:
    default:
        return "INVALID";
    }
}

static CellPPPStatus_t getPPPstatus(Cellular* self) {
    VAR_UNUSED(self);

    static bool firstCheck = true;

    static CellPPPStatus_t previousStatus = CELL_PPP_INVALID;

    static int previousRawStatus = 0;

    int rawStatus = sdkCellularGetPPPStatus();

    CellPPPStatus_t status = CELL_PPP_INVALID;

    switch (rawStatus) {

    case CELLULAR_PPP_INIT:
        status = CELL_PPP_INIT;
        break;

    case CELLULAR_PPP_ING:
        status = CELL_PPP_DIALING;
        break;

    case CELLULAR_PPP_READY:
        status = CELL_PPP_READY;
        break;

    case CELLULAR_PPP_SUCCESS:
        status = CELL_PPP_SUCCESS;
        break;

    case CELLULAR_PPP_FAIL:
        status = CELL_PPP_FAILURE;
        break;

    default:
        status = CELL_PPP_INVALID;
        break;
    }

    /*
     * Do not generate a log on every event-loop iteration.
     */
    if (firstCheck || status != previousStatus ||
        rawStatus != previousRawStatus) {

        LOG_CELL("T3 Cellular: PPP status %s -> %s, raw=%d",
                 pppStatusName(previousStatus), pppStatusName(status),
                 rawStatus);

        previousStatus    = status;
        previousRawStatus = rawStatus;
        firstCheck        = false;
    }

    return status;
}

static CellErr_t startPPPlogin(Cellular* self, const char* apn,
                               const char* user, const char* pass,
                               const char* number) {
    VAR_UNUSED(self);

    /*
     * Log parameter availability without exposing
     * APN configuration or authentication credentials.
     */
    LOG_CELL("T3 Cellular: starting PPP login, "
             "apn=%s, user=%s, password=%s, number=%s",
             apn != NULL ? "provided" : "NULL",
             user != NULL ? "provided" : "NULL",
             pass != NULL ? "provided" : "NULL",
             number != NULL ? "provided" : "NULL");

    int ret = sdkCellularStartPPPLogin(apn, user, pass, number);

    return traceSdkResult("sdkCellularStartPPPLogin", ret);
}

/******************** SIM switching ********************/

static CellErr_t switchSimCardId(uint8_t srcId, uint8_t dstId) {

    LOG_CELL("T3 Cellular: switching SIM, srcId=%u, dstId=%u", (unsigned)srcId,
             (unsigned)dstId);

    if (srcId == dstId) {

        LOG_CELL("T3 Cellular: requested SIM already active");

        return CELL_ERR_OK;
    }

    LOG_CELL("T3 Cellular: closing module before SIM switch");

    int ret = sdkCellularClose();

    if (ret != SDK_CELLULAR_OK) {

        return traceSdkResult("SIM switch: sdkCellularClose", ret);
    }

    LOG_CELL("T3 Cellular: module closed successfully");

    LOG_CELL("T3 Cellular: changing SIM id to %u", (unsigned)dstId);

    ret = sdkCellularIoctl(SDK_CELLULAR_CHANGE_SIM_CARD_ID, dstId, 0);

    if (ret != SDK_CELLULAR_OK) {

        LOG_ERROR("T3 Cellular: switching SIM failed, "
                  "srcId=%u, dstId=%u, ret=%d",
                  (unsigned)srcId, (unsigned)dstId, ret);

        /*
         * Attempt to restore module availability.
         */
        LOG_CELL("T3 Cellular: attempting module recovery");

        int openRet = sdkCellularOpen(NULL);

        traceSdkResult("SIM switch: recovery open", openRet);

        return translateSdkErr(ret);
    }

    LOG_CELL("T3 Cellular: SIM change command succeeded");

    LOG_CELL("T3 Cellular: reopening module");

    ret = sdkCellularOpen(NULL);

    if (ret != SDK_CELLULAR_OK) {

        return traceSdkResult("SIM switch: sdkCellularOpen", ret);
    }

    LOG_CELL("T3 Cellular: SIM switch completed, activeId=%u", (unsigned)dstId);

    return CELL_ERR_OK;
}

/******************** USSD ********************/

static CellErr_t ussdInit(Cellular* self) {
    VAR_UNUSED(self);

    LOG_CELL("T3 Cellular: initializing USSD");

    return traceSdkResult("sdkCellularUSSDInit", sdkCellularUSSDInit());
}

static CellErr_t ussdSend(Cellular* self, char* req, uint8_t dsc) {
    VAR_UNUSED(self);

    LOG_CELL("T3 Cellular: sending USSD request, dsc=%u", (unsigned)dsc);

    return traceSdkResult("sdkCellularUSSDSend", sdkCellularUSSDSend(req, dsc));
}

static CellErr_t ussdRec(Cellular* self, char* buff, size_t size) {
    VAR_UNUSED(self);

    LOG_CELL("T3 Cellular: receiving USSD response, "
             "capacity=%u",
             (unsigned)size);

    return traceSdkResult("sdkCellularUSSDRecv",
                          sdkCellularUSSDRecv(buff, size));
}

static CellErr_t ussdStop(Cellular* self) {
    VAR_UNUSED(self);

    LOG_CELL("T3 Cellular: stopping USSD");

    return traceSdkResult("sdkCellularUSSDStop", sdkCellularUSSDStop());
}

static CellErr_t ussdGetCharset(Cellular* self, char* cs, uint32_t len) {
    VAR_UNUSED(self);

    LOG_CELL("T3 Cellular: retrieving USSD charset");

    return traceSdkResult("sdkCellularUSSDGetCharset",
                          sdkCellularUSSDGetCharset(cs, len));
}

static CellErr_t ussdSetCharset(Cellular* self, char* cs) {
    VAR_UNUSED(self);

    LOG_CELL("T3 Cellular: setting USSD charset");

    return traceSdkResult("sdkCellularUSSDSetCharset",
                          sdkCellularUSSDSetCharset(cs));
}

/******************** Network type ********************/

static const char* netTypeName(CellNeyType_t type) {

    switch (type) {

    case CELL_NET_TYPE_2G:
        return "2G";

    case CELL_NET_TYPE_3G:
        return "3G";

    case CELL_NET_TYPE_4G:
        return "4G";

    default:
        return "INVALID";
    }
}

static CellNeyType_t getNetType(Cellular* self) {
    VAR_UNUSED(self);

    static bool firstCheck = true;

    static CellNeyType_t previousType = CELL_NET_TYPE_INVALID;

    static int previousRawType = 0;

    int ret = sdkCellularGetNetType();

    CellNeyType_t netType = CELL_NET_TYPE_INVALID;

    switch (ret) {

    case CELLULAR_NET_2G:
        netType = CELL_NET_TYPE_2G;
        break;

    case CELLULAR_NET_3G:
        netType = CELL_NET_TYPE_3G;
        break;

    case CELLULAR_NET_4G:
        netType = CELL_NET_TYPE_4G;
        break;

    default:
        netType = CELL_NET_TYPE_INVALID;
        break;
    }

    /*
     * Log network type transitions instead of every query.
     */
    if (firstCheck || netType != previousType || ret != previousRawType) {

        LOG_CELL("T3 Cellular: network type %s -> %s, raw=%d",
                 netTypeName(previousType), netTypeName(netType), ret);

        previousType    = netType;
        previousRawType = ret;
        firstCheck      = false;
    }

    return netType;
}

/******************** SIM status ********************/

static SimStatus_t getSimStatus(Cellular* self, SimCardSlot slot) {
    VAR_UNUSED(self);

    if (slot != SIM_SLOT_1 && slot != SIM_SLOT_2) {

        LOG_ERROR("T3 Cellular: invalid SIM slot=%d", (int)slot);

        return SIM_STATUS_ERR;
    }

    uint8_t id = slot == SIM_SLOT_1 ? 0 : 1;

    LOG_CELL("T3 Cellular: checking SIM status, "
             "slot=%d, sdkId=%u",
             (int)slot, (unsigned)id);

    int ret = sdkCellularIoctl(SDK_CELLULAR_CTL_CHECKSIM, id, 0);

    switch (ret) {

    case SDK_CELLULAR_OK:

        LOG_CELL("T3 Cellular: SIM status OK, slot=%d", (int)slot);

        return SIM_STATUS_OK;

    case SDK_CELLULAR_ERR_SIM:

        LOG_CELL("T3 Cellular: SIM detection failed, "
                 "slot=%d, ret=%d",
                 (int)slot, ret);

        return SIM_STATUS_ERR;

    default:

        LOG_ERROR("T3 Cellular: SIM status query failed, "
                  "slot=%d, ret=%d",
                  (int)slot, ret);

        return SIM_STATUS_ERR;
    }
}

/******************** Active SIM slot ********************/

static CellErr_t getActiveSlot(Cellular* self, SimCardSlot* slot) {
    VAR_UNUSED(self);

    if (slot == NULL) {

        LOG_ERROR("T3 Cellular: getActiveSlot null output");

        return CELL_ERR_OTHER;
    }

    uint8_t id = 0xFF;

    int ret =
        sdkCellularIoctl(SDK_CELLULAR_CHECK_SIM_CARD_ID, (uintptr_t)&id, 0);

    if (ret != SDK_CELLULAR_OK) {

        return traceSdkResult("getActiveSlot", ret);
    }

    switch (id) {

    case 0:

        *slot = SIM_SLOT_1;

        LOG_CELL("T3 Cellular: active SIM slot=1, sdkId=0");

        return CELL_ERR_OK;

    case 1:

        *slot = SIM_SLOT_2;

        LOG_CELL("T3 Cellular: active SIM slot=2, sdkId=1");

        return CELL_ERR_OK;

    default:

        LOG_ERROR("T3 Cellular: invalid active SIM id=%u", (unsigned)id);

        return CELL_ERR_SIM_ERROR;
    }
}

/******************** SIM selection ********************/

static CellErr_t selectSim(Cellular* self, SimCardSlot slot) {

    if (slot != SIM_SLOT_1 && slot != SIM_SLOT_2)
        return CELL_ERR_SIM_ERROR;

    SimCardSlot currentSlot;

    CellErr_t err = getActiveSlot(self, &currentSlot);

    if (err != CELL_ERR_OK)
        return err;

    if (currentSlot == slot) {
        LOG_CELL("T3 Cellular: SIM already selected");
        return CELL_ERR_OK;
    }

    uint8_t sdkSlot = slot == SIM_SLOT_1 ? 1 : 2;

    LOG_CELL("T3 Cellular: requesting SIM switch, "
             "sdkSlot=%u",
             (unsigned)sdkSlot);

    int ret = sdkCellularSelectSim(sdkSlot);

    LOG_CELL("T3 Cellular: selectSim returned %d", ret);

    if (ret == SDK_CELLULAR_OK || ret == SDK_CELLULAR_SEARCHING) {

        LOG_CELL("T3 Cellular: waiting for SIM switch verification");

        return CELL_ERR_PENDING;
    }

    return translateSdkErr(ret);
}

/******************** Constructor ********************/

OOP_CTOR(CellT3Rtos) {

    LOG_CELL("T3 Cellular: constructing driver");

    self->base.vtable.init              = init;
    self->base.vtable.open              = open;
    self->base.vtable.close             = close;
    self->base.vtable.getNetType        = getNetType;
    self->base.vtable.getPPPstatus      = getPPPstatus;
    self->base.vtable.getSignalStrength = getSignalStrength;
    self->base.vtable.startPPPlogin     = startPPPlogin;

    self->base.vtable.ussdGetCharset = ussdGetCharset;
    self->base.vtable.ussdSetCharset = ussdSetCharset;
    self->base.vtable.ussdInit       = ussdInit;
    self->base.vtable.ussdRec        = ussdRec;
    self->base.vtable.ussdSend       = ussdSend;
    self->base.vtable.ussdStop       = ussdStop;

    self->base.vtable.getSimInfo    = getSimInfo;
    self->base.vtable.selectSim     = selectSim;
    self->base.vtable.getSimStatus  = getSimStatus;
    self->base.vtable.getImei       = getImei;
    self->base.vtable.getActiveSlot = getActiveSlot;

    LOG_CELL("T3 Cellular: driver construction completed");
}

#endif