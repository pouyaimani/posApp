#include "cellular.h"
#include "sys/sys.h"
#include "eventloop.h"
#include "eventAll.h"
#include "logger.h"
#include "timer.h"
#include "error.h"

Cellular* __cellular;

#ifdef DEVICE_TRENDITT3RTOS
#include "t3Rtos/cell_t3Rtos.h"

static void constructT3Rtos() {
    static CellT3Rtos obj;
    __cellular = (Cellular*)&obj;
    OOP_CALL_CTOR(Cellular, __cellular);
    OOP_CALL_CTOR(CellT3Rtos, &obj);
}

#endif

#define SIM_SWITCH_TIMEOUT 45000U

static SimCardSlot requestedSlot;

static uint32_t simSwitchTick;

static CellSimSwitchStatus_t simSwitchStatus = CELL_SIM_SWITCH_IDLE;

#define LOGIN_TIME_OUT      30000U
#define LOGIN_POLL_INTERVAL 500U

#define CELL_SIM_DETECT_TIMEOUT_MS 30000U
#define CELL_OPEN_TIMEOUT_MS       30000U
#define CELL_SIM_POLL_INTERVAL_MS  1000U
#define OPEN_RETRY_INTERVAL        100U

static bool        loginInProgress    = false;
static bool        loginResultPending = false;
static bool        loginRequested     = false;
static bool        loginDraining      = false;
static bool        simDetected        = false;
static SimCardSlot preparedSlot;
static bool        preparedSlotValid = false;
static uint32_t    simProbeTick;
static bool        preparedSlotPending = false;

static CellOpenReason_t openReason = CELL_OPEN_REASON_NONE;

static uint32_t loginTick;
static uint32_t loginPollTick;

static CellPPPStatus_t loginResult = CELL_PPP_INVALID;

typedef struct {
    bool        valid;
    SimCardSlot slot;
    CellErr_t   result;
} ActiveSimCache_t;

static ActiveSimCache_t activeSimCache = {.valid  = false,
                                          .result = CELL_ERR_OTHER};

#define OPEN_TIMEOUT        30000U
#define OPEN_RETRY_INTERVAL 100U

static CellOpenStatus_t openStatus = CELL_OPEN_IDLE;

static uint32_t openTick;
static uint32_t openRetryTick;
static uint32_t openAttempts;

static bool recoveryRequired = false;

#define CELL_IMEI_CAPACITY 32U

typedef struct {
    bool        valid;
    SimCardSlot slot;
    CellSimInfo info;
} SimInfoCache_t;

typedef struct {
    bool valid;
    char imei[CELL_IMEI_CAPACITY];
} ImeiCache_t;

static SimInfoCache_t simInfoCache = {0};
static ImeiCache_t    imeiCache    = {0};

#define SIM_INSPECTION_SLOT_COUNT 2U

static CellSimInspection_t simInspectionCache[SIM_INSPECTION_SLOT_COUNT];

static bool simInspectionValid[SIM_INSPECTION_SLOT_COUNT];

static void checkOpenResult(void);

static void finishOpenTimeout(CellOpenReason_t reason) {

    getEventloop()->unregisterChecker(checkOpenResult);

    openReason       = reason;
    openStatus       = CELL_OPEN_TIMEOUT;
    recoveryRequired = true;

    LOG_ERROR("Cellular: module open timeout, "
              "reason=%d, attempts=%u, elapsed=%u, simDetected=%d",
              (int)openReason, (unsigned)openAttempts,
              (unsigned)(GET_TICK() - openTick), (int)simDetected);
}

static int getSimInspectionIndex(SimCardSlot slot) {

    switch (slot) {

    case SIM_SLOT_1:
        return 0;

    case SIM_SLOT_2:
        return 1;

    default:
        return -1;
    }
}

static void checkCellLoginResult(void);

static void finishPPPMonitor(void) {

    getEventloop()->unregisterChecker(checkCellLoginResult);

    loginInProgress    = false;
    loginResultPending = false;
    loginRequested     = false;
    loginDraining      = false;

    LOG_CELL("Cellular: PPP monitor released");
}

static void setPPPLoginResult(CellPPPStatus_t result, bool drain) {

    loginResult        = result;
    loginResultPending = true;
    loginDraining      = drain;
}

static bool isOpening(void) { return openStatus == CELL_OPEN_PENDING; }

static CellOpenStatus_t getOpenStatus(void) { return openStatus; }

static bool isSimSwitchInProgress(void) {
    return simSwitchStatus == CELL_SIM_SWITCH_PENDING;
}

static bool isBusy(void) {

    return isOpening() || loginInProgress || isSimSwitchInProgress() ||
           simSwitchStatus == CELL_SIM_SWITCH_TIMEOUT || recoveryRequired;
}

static void setActiveSlotCache(SimCardSlot slot) {

    activeSimCache.slot   = slot;
    activeSimCache.result = CELL_ERR_OK;
    activeSimCache.valid  = true;

    LOG_CELL("Cellular: active SIM cache updated, slot=%d", (int)slot);
}

static CellErr_t refreshActiveSlot(SimCardSlot* slot) {

    if (slot == NULL)
        return CELL_ERR_OTHER;

    SimCardSlot activeSlot;

    CellErr_t err = OOP_CALL(__cellular, getActiveSlot, &activeSlot);

    if (err != CELL_ERR_OK) {

        activeSimCache.valid  = false;
        activeSimCache.result = err;

        LOG_ERROR("Cellular: active SIM refresh failed, err=%d", (int)err);

        return err;
    }

    setActiveSlotCache(activeSlot);

    *slot = activeSlot;

    return CELL_ERR_OK;
}

static CellErr_t getActiveSlot(SimCardSlot* slot) {

    if (slot == NULL)
        return CELL_ERR_OTHER;

    if (!activeSimCache.valid)
        return activeSimCache.result;

    *slot = activeSimCache.slot;

    return CELL_ERR_OK;
}

static void invalidateSimInfo(void) {

    memset(&simInfoCache, 0, sizeof(simInfoCache));
}

static void invalidateActiveSlot(void) {

    activeSimCache.valid  = false;
    activeSimCache.result = CELL_ERR_OTHER;

    invalidateSimInfo();

    LOG_CELL("Cellular: active SIM cache invalidated");
}

static void checkOpenResult(void) {

    if (!isOpening())
        return;

    uint32_t now = GET_TICK();

    /* Overall opening deadline. */
    if ((uint32_t)(now - openTick) >= CELL_OPEN_TIMEOUT_MS) {

        finishOpenTimeout(CELL_OPEN_REASON_MODULE_TIMEOUT);

        return;
    }

    if ((uint32_t)(now - openRetryTick) < OPEN_RETRY_INTERVAL)
        return;

    openAttempts++;

    CellErr_t err = OOP_CALL(__cellular, open);

    openRetryTick = GET_TICK();

    if (err == CELL_ERR_OK) {

        getEventloop()->unregisterChecker(checkOpenResult);

        openStatus = CELL_OPEN_SUCCESS;

        LOG_CELL("Cellular: module opened, attempts=%u, elapsed=%u",
                 (unsigned)openAttempts, (unsigned)(GET_TICK() - openTick));

        return;
    }

#ifdef DEVICE_TRENDITT3RTOS

    /*
     * Experimental early SIM detection.
     * Only applicable to a successfully selected SIM slot.
     */
    if (preparedSlotValid && !simDetected) {

        now = GET_TICK();

        uint32_t elapsed = now - openTick;

        bool detectTimeout =
            !preparedSlotPending && elapsed >= CELL_SIM_DETECT_TIMEOUT_MS;

        if (detectTimeout ||
            (uint32_t)(now - simProbeTick) >= CELL_SIM_POLL_INTERVAL_MS) {

            SimStatus_t status =
                OOP_CALL(__cellular, getSimStatus, preparedSlot);

            simProbeTick  = GET_TICK();
            openRetryTick = simProbeTick;

            if (status == SIM_STATUS_OK) {

                simDetected = true;

                LOG_TRACE("Cellular: SIM detected, "
                          "slot=%d, elapsed=%u",
                          (int)preparedSlot,
                          (unsigned)(simProbeTick - openTick));

            } else if (detectTimeout) {

                LOG_WARN("Cellular: SIM detection timeout, slot=%d",
                         (int)preparedSlot);

                finishOpenTimeout(CELL_OPEN_REASON_SIM_DETECT_TIMEOUT);

                return;
            }
        }
    }

#endif

    if (openAttempts == 1 || openAttempts % 10 == 0) {

        LOG_WARN("Cellular: open attempt=%u, err=%d", (unsigned)openAttempts,
                 (int)err);
    }
}

static bool isPPPLoginInProgress(void) { return loginInProgress; }

static void checkCellLoginResult(void) {

    if (!loginInProgress)
        return;

    uint32_t now = GET_TICK();

    if (!loginResultPending) {

        if ((uint32_t)(now - loginPollTick) < LOGIN_POLL_INTERVAL)
            return;

        loginPollTick = now;

        CellPPPStatus_t st = OOP_CALL(__cellular, getPPPstatus);

        /*
         * Monitor an unresolved operation after the
         * application has already received its result.
         */
        if (loginDraining) {

            if (st == CELL_PPP_SUCCESS || st == CELL_PPP_FAILURE) {

                LOG_CELL("Cellular: late PPP result, status=%d", (int)st);

                finishPPPMonitor();
            }

            return;
        }

        /*
         * Handle terminal hardware states.
         */
        if (st == CELL_PPP_SUCCESS) {

            LOG_CELL("Cellular: PPP connected");

            setPPPLoginResult(CELL_PPP_SUCCESS, false);

        } else if (st == CELL_PPP_FAILURE) {

            LOG_ERROR("Cellular: PPP connection failed");

            setPPPLoginResult(CELL_PPP_FAILURE, false);

            /*
             * Check timeout before submitting a dialing request.
             */
        } else if ((uint32_t)(GET_TICK() - loginTick) >= LOGIN_TIME_OUT) {

            LOG_ERROR("Cellular: PPP timeout, status=%d", (int)st);

            setPPPLoginResult(CELL_PPP_TIMEOUT, true);

        } else {

            switch (st) {

            case CELL_PPP_READY:

                if (loginRequested)
                    return;

                /*
                 * Submit the dialing request only once
                 * per connection operation.
                 */
                loginRequested = true;

                LOG_CELL("Cellular: modem ready, starting PPP");

                CellErr_t err =
                    OOP_CALL(__cellular, startPPPlogin, NULL, NULL, NULL, NULL);

                if (err != CELL_ERR_OK) {

                    LOG_ERROR("Cellular: PPP request rejected, err=%d",
                              (int)err);

                    /*
                     * The SDK may have partially initiated
                     * the operation despite its error.
                     */
                    setPPPLoginResult(CELL_PPP_FAILURE, true);

                } else {

                    LOG_CELL("Cellular: PPP request accepted");

                    return;
                }

                break;

            case CELL_PPP_INIT:
            case CELL_PPP_DIALING:
            case CELL_PPP_INVALID:
            default:

                /* Wait for readiness or completion. */
                return;
            }
        }
    }

    /*
     * Dispatch the operation result.
     * Retry allocation if memory is temporarily unavailable.
     */
    CellEvent* ev = (CellEvent*)createEvent(SM_EVENT_CELLULAR);

    if (ev == NULL)
        return;

    ev->pppSt = loginResult;

    loginResultPending = false;

    if (!loginDraining) {

        finishPPPMonitor();

    } else {

        LOG_CELL("Cellular: PPP operation draining");
    }

    DISPATCH_EVENT(ev);
}

static CellErr_t startPPPlogin(const char* apn, const char* user,
                               const char* pass, const char* dialnum) {

    if (isBusy()) {

        LOG_WARN("Cellular: PPP login rejected, HAL busy");

        return CELL_ERR_OTHER;
    }

    /*
     * Currently support default PPP configuration only.
     * Parameters would otherwise need to be retained
     * until the modem becomes ready.
     */
    if (apn != NULL || user != NULL || pass != NULL || dialnum != NULL) {

        LOG_WARN("Cellular: custom PPP configuration "
                 "is not supported asynchronously");

        return CELL_ERR_OTHER;
    }

    loginRequested     = false;
    loginResultPending = false;
    loginDraining      = false;
    loginResult        = CELL_PPP_INVALID;

    loginTick     = GET_TICK();
    loginPollTick = loginTick - LOGIN_POLL_INTERVAL;

    loginInProgress = true;

    getEventloop()->registerChecker(checkCellLoginResult);

    LOG_CELL("Cellular: PPP connection monitor started");

    return CELL_ERR_OK;
}

static SimStatus_t getActiveSimStatus(void) {
    SimCardSlot slot;

    if (isBusy())
        return SIM_STATUS_UNKNOWN;

    if (getActiveSlot(&slot) != CELL_ERR_OK)
        return SIM_STATUS_UNKNOWN;

    return OOP_CALL(__cellular, getSimStatus, slot);
}

static CellSimSwitchStatus_t getSimSwitchStatus(void) {
    return simSwitchStatus;
}

static void checkSimSwitchResult(void) {

    if (!isSimSwitchInProgress())
        return;

    if ((uint32_t)(GET_TICK() - simSwitchTick) < SIM_SWITCH_TIMEOUT)
        return;

    getEventloop()->unregisterChecker(checkSimSwitchResult);

    invalidateActiveSlot();

    simSwitchStatus = CELL_SIM_SWITCH_TIMEOUT;

    LOG_ERROR("Cellular: SIM switch timeout, slot=%d", (int)requestedSlot);
}

static CellErr_t selectSim(SimCardSlot slot) {

    if (slot != SIM_SLOT_1 && slot != SIM_SLOT_2) {

        return CELL_ERR_SIM_ERROR;
    }

    if (isBusy()) {

        LOG_WARN("Cellular: selectSim rejected, HAL busy");

        return CELL_ERR_OTHER;
    }

    if (activeSimCache.valid && activeSimCache.slot == slot) {

        simSwitchStatus = CELL_SIM_SWITCH_SUCCESS;

        LOG_CELL("Cellular: requested SIM already active");

        return CELL_ERR_OK;
    }

    invalidateActiveSlot();

    requestedSlot = slot;

    simSwitchStatus = CELL_SIM_SWITCH_PENDING;

    CellErr_t err = OOP_CALL(__cellular, selectSim, slot);

    switch (err) {

    case CELL_ERR_OK:

        setActiveSlotCache(slot);

        simSwitchStatus = CELL_SIM_SWITCH_SUCCESS;

        LOG_CELL("Cellular: SIM selection succeeded");

        break;

    case CELL_ERR_PENDING:

        simSwitchTick = GET_TICK();

        getEventloop()->registerChecker(checkSimSwitchResult);

        LOG_CELL("Cellular: SIM switch pending");

        break;

    default:

        simSwitchStatus = CELL_SIM_SWITCH_FAILURE;

        LOG_ERROR("Cellular: SIM selection failed, err=%d", (int)err);

        break;
    }

    return err;
}

static CellErr_t startOpen(void) {

    if (isBusy()) {

        LOG_WARN("Cellular: module open rejected, HAL busy");

        return CELL_ERR_OTHER;
    }

    invalidateActiveSlot();

    openAttempts = 0;
    simDetected  = false;
    openReason   = CELL_OPEN_REASON_NONE;

    openTick      = GET_TICK();
    openRetryTick = openTick - OPEN_RETRY_INTERVAL;
    simProbeTick  = openTick - CELL_SIM_POLL_INTERVAL_MS;

    openStatus = CELL_OPEN_PENDING;

    getEventloop()->registerChecker(checkOpenResult);

    LOG_CELL("Cellular: module opening started");

    return CELL_ERR_PENDING;
}

static CellErr_t closeModule(void) {

    if (isOpening() || isSimSwitchInProgress())
        return CELL_ERR_OTHER;

    if (loginInProgress && (!loginDraining || loginResultPending)) {

        return CELL_ERR_OTHER;
    }

    recoveryRequired  = true;
    preparedSlotValid = false;
    simDetected       = false;

    invalidateActiveSlot();

    CellErr_t err = OOP_CALL(__cellular, close);

    if (err != CELL_ERR_OK) {

        LOG_ERROR("Cellular: module close failed, err=%d", (int)err);

        return err;
    }

    if (loginInProgress)
        finishPPPMonitor();

    simSwitchStatus = CELL_SIM_SWITCH_IDLE;
    openStatus      = CELL_OPEN_IDLE;
    openReason      = CELL_OPEN_REASON_NONE;

    recoveryRequired = false;

    LOG_CELL("Cellular: module closed");

    return CELL_ERR_OK;
}

static CellErr_t prepareSim(SimCardSlot slot) {

    if (slot != SIM_SLOT_1 && slot != SIM_SLOT_2)
        return CELL_ERR_OTHER;

    LOG_CELL("Cellular: preparing SIM, slot=%d", (int)slot);

    CellErr_t err = closeModule();

    if (err != CELL_ERR_OK) {

        LOG_ERROR("Cellular: module close failed, err=%d", (int)err);

        return err;
    }

    err = OOP_CALL(__cellular, selectSim, slot);

    switch (err) {

    case CELL_ERR_OK:

        preparedSlot        = slot;
        preparedSlotValid   = true;
        preparedSlotPending = false;

        LOG_CELL("Cellular: SIM selection accepted");

        break;

    case CELL_ERR_PENDING:

        preparedSlot        = slot;
        preparedSlotValid   = true;
        preparedSlotPending = true;

        LOG_CELL("Cellular: SIM selection pending");

        break;

    default:

        LOG_ERROR("Cellular: SIM selection failed, err=%d", (int)err);

        break;
    }

    return err;
}

static CellErr_t recoverModule(void) {

    CellErr_t err = closeModule();

    if (err != CELL_ERR_OK)
        return err;

    return startOpen();
}

static CellErr_t refreshSimInfo(void) {

    SimCardSlot slot;

    if (__cellular->isBusy() ||
        __cellular->getOpenStatus() != CELL_OPEN_SUCCESS ||
        __cellular->getActiveSlot(&slot) != CELL_ERR_OK) {

        return CELL_ERR_OTHER;
    }

    /* Already cached for the verified active SIM. */

    if (simInfoCache.valid && simInfoCache.slot == slot) {

        return CELL_ERR_OK;
    }

    invalidateSimInfo();

    CellSimInfo info = {0};

    CellErr_t err = OOP_CALL(__cellular, getSimInfo, &info);

    if (err != CELL_ERR_OK) {

        LOG_WARN("Cellular: SIM info refresh failed=%d", (int)err);

        return err;
    }

    simInfoCache.info  = info;
    simInfoCache.slot  = slot;
    simInfoCache.valid = true;

    LOG_CELL("Cellular: SIM info cached, slot=%d", (int)slot);

    return CELL_ERR_OK;
}

static CellErr_t getCachedSimInfo(CellSimInfo* info) {

    if (info == NULL)
        return CELL_ERR_OTHER;

    memset(info, 0, sizeof(*info));

    SimCardSlot slot;

    if (!simInfoCache.valid ||
        __cellular->getActiveSlot(&slot) != CELL_ERR_OK ||
        simInfoCache.slot != slot) {

        return CELL_ERR_OTHER;
    }

    *info = simInfoCache.info;

    return CELL_ERR_OK;
}

static int8_t refreshImei(void) {

    if (imeiCache.valid)
        return ERR_OK;

    if (__cellular->isBusy() ||
        __cellular->getOpenStatus() != CELL_OPEN_SUCCESS) {

        return ERR_NOK;
    }

    memset(imeiCache.imei, 0, sizeof(imeiCache.imei));

    int8_t ret =
        OOP_CALL(__cellular, getImei, imeiCache.imei, sizeof(imeiCache.imei));

    if (ret != ERR_OK || imeiCache.imei[0] == '\0') {

        memset(imeiCache.imei, 0, sizeof(imeiCache.imei));

        return ERR_NOK;
    }

    imeiCache.valid = true;

    LOG_CELL("Cellular: IMEI cached");

    return ERR_OK;
}

static int8_t getCachedImei(char* imei, size_t size) {

    if (imei == NULL || size == 0)
        return ERR_NOK;

    imei[0] = '\0';

    if (!imeiCache.valid)
        return ERR_NOK;

    size_t len = strlen(imeiCache.imei);

    if (len >= size)
        return ERR_NOK;

    memcpy(imei, imeiCache.imei, len + 1U);

    return ERR_OK;
}

static void cacheSimInspection(SimCardSlot slot, bool detected) {

    int idx = getSimInspectionIndex(slot);

    if (idx < 0)
        return;

    CellSimInspection_t inspection = {0};

    inspection.slot = slot;

    if (detected) {

        SimCardSlot activeSlot;

        if (__cellular->getActiveSlot(&activeSlot) == CELL_ERR_OK &&
            activeSlot == slot) {

            inspection.detected = true;

            inspection.infoValid =
                __cellular->getCachedSimInfo(&inspection.info) == CELL_ERR_OK;
        }
    }

    simInspectionCache[idx] = inspection;
    simInspectionValid[idx] = true;

    LOG_CELL("Cellular: SIM inspection cached, "
             "slot=%d, detected=%d, infoValid=%d",
             (int)slot, (int)inspection.detected, (int)inspection.infoValid);
}

static bool getSimInspection(SimCardSlot          slot,
                             CellSimInspection_t* inspection) {

    if (inspection == NULL)
        return false;

    memset(inspection, 0, sizeof(*inspection));

    inspection->slot = slot;

    int idx = getSimInspectionIndex(slot);

    if (idx < 0 || !simInspectionValid[idx])
        return false;

    *inspection = simInspectionCache[idx];

    return true;
}

static CellOpenReason_t getOpenReason(void) { return openReason; }

OOP_CTOR(Cellular) {
    memset(&self->vtable, 0, sizeof(self->vtable));

    /* Module lifecycle */
    /* Module lifecycle */
    self->startOpen     = startOpen;
    self->getOpenStatus = getOpenStatus;
    self->getOpenReason = getOpenReason;
    self->isOpening     = isOpening;
    self->recoverModule = recoverModule;

    /* PPP management */
    self->startPPPlogin        = startPPPlogin;
    self->getActiveSimStatus   = getActiveSimStatus;
    self->isPPPLoginInProgress = isPPPLoginInProgress;

    /* SIM switching */
    self->selectSim             = selectSim;
    self->getSimSwitchStatus    = getSimSwitchStatus;
    self->isSimSwitchInProgress = isSimSwitchInProgress;

    /* Operation management */
    self->isBusy = isBusy;

    /* Active SIM cache */
    self->getActiveSlot        = getActiveSlot;
    self->refreshActiveSlot    = refreshActiveSlot;
    self->invalidateActiveSlot = invalidateActiveSlot;

    self->closeModule = closeModule;

    self->prepareSim = prepareSim;

    self->refreshSimInfo   = refreshSimInfo;
    self->getCachedSimInfo = getCachedSimInfo;

    self->refreshImei   = refreshImei;
    self->getCachedImei = getCachedImei;

    self->cacheSimInspection = cacheSimInspection;
    self->getSimInspection   = getSimInspection;

    celEventRegister();
}

Cellular* cellular() {
    CALL_ONCE(
#ifdef DEVICE_TRENDITT3RTOS
        constructT3Rtos();
#else
#error Deivce cellular is undefined. Make sure correct device is chosen and its cellular driver is developed.
#endif
    );
    return __cellular;
}