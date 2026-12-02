#include "cellular.h"
#include "sys/sys.h"
#include "eventloop.h"
#include "eventAll.h"
#include "logger.h"
#include "timer.h"
#include "error.h"

Cellular* __cellular;

#define SIM_SWITCH_TIMEOUT       45000U
#define SIM_SWITCH_POLL_INTERVAL 1000U

static SimCardSlot requestedSlot;

static uint32_t simSwitchTick;
static uint32_t simPollTick;

static CellSimSwitchStatus_t simSwitchStatus = CELL_SIM_SWITCH_IDLE;

#define LOGIN_TIME_OUT      30000U
#define LOGIN_POLL_INTERVAL 500U

static bool loginInProgress    = false;
static bool loginResultPending = false;
static bool loginTimedOut      = false;

static uint32_t loginTick;
static uint32_t loginPollTick;

static CellPPPStatus_t loginResult = CELL_PPP_INVALID;

#ifdef DEVICE_TRENDITT3RTOS
#include "t3Rtos/cell_t3Rtos.h"

static void constructT3Rtos() {
    static CellT3Rtos obj;
    __cellular = (Cellular*)&obj;
    OOP_CALL_CTOR(Cellular, __cellular);
    OOP_CALL_CTOR(CellT3Rtos, &obj);
}

#endif

static bool isPPPLoginInProgress(void) { return loginInProgress; }

static void checkCellLoginResult(void) {

    if (!loginInProgress)
        return;

    uint32_t now = GET_TICK();

    if (!loginResultPending) {

        if (now - loginPollTick < LOGIN_POLL_INTERVAL)
            return;

        loginPollTick = now;

        CellPPPStatus_t st = OOP_CALL(__cellular, getPPPstatus);

        /*
         * After timeout, continue monitoring the modem
         * without dispatching another completion event.
         */
        if (loginTimedOut) {

            if (st == CELL_PPP_SUCCESS || st == CELL_PPP_FAILURE) {

                LOG_CELL("Cellular: PPP completed after "
                         "timeout, status=%d",
                         (int)st);

                getEventloop()->unregisterChecker(checkCellLoginResult);

                loginInProgress = false;
                loginTimedOut   = false;
            }

            return;
        }

        if (st == CELL_PPP_SUCCESS || st == CELL_PPP_FAILURE) {

            loginResult        = st;
            loginResultPending = true;

        } else if (now - loginTick >= LOGIN_TIME_OUT) {

            LOG_ERROR("Cellular: PPP login timeout, "
                      "status=%d, elapsed=%u",
                      (int)st, (unsigned)(now - loginTick));

            loginResult        = CELL_PPP_TIMEOUT;
            loginResultPending = true;

        } else {
            return;
        }
    }

    CellEvent* ev = (CellEvent*)createEvent(SM_EVENT_CELLULAR);

    if (ev == NULL)
        return;

    ev->pppSt = loginResult;

    loginResultPending = false;

    if (loginResult == CELL_PPP_TIMEOUT) {

        /*
         * Notify the application but keep HAL ownership
         * until dialing actually terminates.
         */
        loginTimedOut = true;

        LOG_CELL("Cellular: waiting for late PPP result");

    } else {

        getEventloop()->unregisterChecker(checkCellLoginResult);

        loginInProgress = false;
        loginTimedOut   = false;
    }

    DISPATCH_EVENT(ev);
}

static bool isSimSwitchInProgress(void) {
    return simSwitchStatus == CELL_SIM_SWITCH_PENDING;
}

static bool isBusy(void) {
    return loginInProgress || isSimSwitchInProgress() ||
           simSwitchStatus == CELL_SIM_SWITCH_TIMEOUT;
}

static CellErr_t startPPPlogin(const char* apn, const char* user,
                               const char* pass, const char* dialnum) {

    if (isBusy()) {

        LOG_WARN("Cellular: PPP login rejected, HAL busy");

        return CELL_ERR_OTHER;
    }

    CellPPPStatus_t st = OOP_CALL(__cellular, getPPPstatus);

    LOG_CELL("Cellular: PPP status before login=%d", (int)st);

    loginResultPending = false;
    loginTimedOut      = false;
    loginResult        = CELL_PPP_INVALID;

    switch (st) {

    case CELL_PPP_SUCCESS:

        /*
         * Already connected. Dispatch success through
         * the checker without restarting PPP.
         */
        LOG_CELL("Cellular: PPP already connected");

        loginResult        = CELL_PPP_SUCCESS;
        loginResultPending = true;

        break;

    case CELL_PPP_DIALING:

        /*
         * Adopt the existing dialing operation.
         * Do not submit a duplicate SDK request.
         */
        LOG_CELL("Cellular: PPP already dialing, "
                 "monitoring existing operation");

        break;

    default: {

        LOG_CELL("Cellular: requesting new PPP login");

        CellErr_t err =
            OOP_CALL(__cellular, startPPPlogin, apn, user, pass, dialnum);

        if (err != CELL_ERR_OK) {

            LOG_ERROR("Cellular: PPP start failed, err=%d", (int)err);

            return err;
        }

        break;
    }
    }

    loginTick       = GET_TICK();
    loginPollTick   = loginTick;
    loginInProgress = true;

    getEventloop()->registerChecker(checkCellLoginResult);

    LOG_CELL("Cellular: PPP checker registered");

    return CELL_ERR_OK;
}

static SimStatus_t getActiveSimStatus(void) {
    SimCardSlot slot;

    if (OOP_CALL(__cellular, getActiveSlot, &slot) != CELL_ERR_OK)
        return SIM_STATUS_UNKNOWN;

    return OOP_CALL(__cellular, getSimStatus, slot);
}

static CellSimSwitchStatus_t getSimSwitchStatus(void) {
    return simSwitchStatus;
}

static void checkSimSwitchResult(void) {

    if (!isSimSwitchInProgress())
        return;

    uint32_t now = GET_TICK();

    if (now - simSwitchTick >= SIM_SWITCH_TIMEOUT) {

        LOG_ERROR("Cellular: SIM switch timeout, slot=%d", (int)requestedSlot);

        getEventloop()->unregisterChecker(checkSimSwitchResult);

        simSwitchStatus = CELL_SIM_SWITCH_TIMEOUT;

        return;
    }

    if (now - simPollTick < SIM_SWITCH_POLL_INTERVAL)
        return;

    simPollTick = now;

    SimCardSlot activeSlot;

    CellErr_t err = OOP_CALL(__cellular, getActiveSlot, &activeSlot);

    if (err != CELL_ERR_OK) {

        LOG_CELL("Cellular: active SIM unavailable, err=%d", (int)err);

        return;
    }

    LOG_CELL("Cellular: requested slot=%d, active slot=%d", (int)requestedSlot,
             (int)activeSlot);

    if (activeSlot != requestedSlot)
        return;

    getEventloop()->unregisterChecker(checkSimSwitchResult);

    simSwitchStatus = CELL_SIM_SWITCH_SUCCESS;

    LOG_CELL("Cellular: active SIM verified, slot=%d", (int)activeSlot);
}

static CellErr_t selectSim(SimCardSlot slot) {

    if (isBusy()) {

        LOG_WARN("Cellular: selectSim rejected, HAL busy");

        return CELL_ERR_OTHER;
    }

    requestedSlot = slot;

    simSwitchStatus = CELL_SIM_SWITCH_PENDING;

    LOG_CELL("Cellular: requesting SIM selection, slot=%d", (int)slot);

    CellErr_t err = OOP_CALL(__cellular, selectSim, slot);

    switch (err) {

    case CELL_ERR_OK:

        /*
         * The driver reports that the requested slot
         * is already selected.
         */
        simSwitchStatus = CELL_SIM_SWITCH_SUCCESS;

        LOG_CELL("Cellular: SIM already selected");

        return CELL_ERR_OK;

    case CELL_ERR_PENDING:

        simSwitchTick = GET_TICK();
        simPollTick   = simSwitchTick;

        getEventloop()->registerChecker(checkSimSwitchResult);

        LOG_CELL("Cellular: SIM switch checker registered");

        return CELL_ERR_PENDING;

    default:

        simSwitchStatus = CELL_SIM_SWITCH_FAILURE;

        LOG_ERROR("Cellular: SIM selection failed, err=%d", (int)err);

        return err;
    }
}

OOP_CTOR(Cellular) {
    memset(&self->vtable, 0, sizeof(self->vtable));

    self->startPPPlogin        = startPPPlogin;
    self->getActiveSimStatus   = getActiveSimStatus;
    self->isPPPLoginInProgress = isPPPLoginInProgress;

    self->selectSim             = selectSim;
    self->getSimSwitchStatus    = getSimSwitchStatus;
    self->isSimSwitchInProgress = isSimSwitchInProgress;
    self->isBusy                = isBusy;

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