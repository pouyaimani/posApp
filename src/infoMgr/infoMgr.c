#include "infoMgr.h"
#include "logger.h"
#include "utility/utility.h"
#include "phrases/phrases.h"
#include "error.h"
#include "states/states.h"
#include "ui/devInfoPage.h"
#include "receipt/receiptTemplates.h"
#include "statusBar/statusBar.h"
#include "display/display.h"

#define INFO_TIMEOUT 5000

static InfoMgr __infomgr;

static lv_obj_t* devInfoPage;
static lv_obj_t* shiftMenu;

InfoFinishCtx infoFinishCtx;

/* --------------------------------------------------------------------------
 * Trace Helpers
 * -------------------------------------------------------------------------- */

static const char* infoModeStr(int mode) {
    switch (mode) {
    case INFO_MODE_NORMAL:
        return "NORMAL";

    case INFO_MODE_DEV_INFO:
        return "DEV_INFO";

    case INFO_MODE_DIGITAL_REC:
        return "DIGITAL_REC";

    case INFO_MODE_SHIFT:
        return "SHIFT";

    default:
        return "UNKNOWN";
    }
}

static const char* infoResultStr(InfoResult result) {
    switch (result) {
    case INFO_RES_FINISH:
        return "FINISH";

    case INFO_RES_CANCEL:
        return "CANCEL";

    case INFO_RES_TIMEOUT:
        return "TIMEOUT";

    default:
        return "UNKNOWN";
    }
}

/* --------------------------------------------------------------------------
 * Common Finish Context
 * -------------------------------------------------------------------------- */

void infoDoneCommon(InfoResult result, void* userData) {
    LOG_INFMGR("infoDoneCommon: ENTER result=%s(%d), userData=%p",
               infoResultStr(result), (int)result, userData);

    LOG_INFMGR("infoDoneCommon: onFinish=%p, onCancel=%p",
               (void*)infoFinishCtx.onFinish, (void*)infoFinishCtx.onCancel);

    if (result == INFO_RES_FINISH) {

        LOG_INFMGR("infoDoneCommon: handling FINISH result");

        if (infoFinishCtx.onFinish) {
            LOG_INFMGR("infoDoneCommon: transitioning to finish state=%p",
                       (void*)infoFinishCtx.onFinish);

            SM_GOTO(infoFinishCtx.onFinish);
        } else {
            LOG_INFMGR("infoDoneCommon: finish state not configured");
        }

    } else if (result == INFO_RES_CANCEL) {

        LOG_INFMGR("infoDoneCommon: handling CANCEL result");

        if (infoFinishCtx.onCancel) {
            LOG_INFMGR("infoDoneCommon: transitioning to cancel state=%p",
                       (void*)infoFinishCtx.onCancel);

            SM_GOTO(infoFinishCtx.onCancel);
        } else {
            LOG_INFMGR("infoDoneCommon: cancel state not configured");
        }

    } else if (result == INFO_RES_TIMEOUT) {

        LOG_INFMGR("infoDoneCommon: handling TIMEOUT result");

        if (infoFinishCtx.onCancel) {
            LOG_INFMGR(
                "infoDoneCommon: timeout, transitioning to cancel state=%p",
                (void*)infoFinishCtx.onCancel);

            SM_GOTO(infoFinishCtx.onCancel);
        } else {
            LOG_INFMGR("infoDoneCommon: timeout state not configured");
        }

    } else {
        LOG_ERROR("infoDoneCommon: unknown result=%d", (int)result);
    }

    LOG_INFMGR("infoDoneCommon: EXIT");
}

void infoMgrsetCommon(State* onFinish, State* onCancel) {
    LOG_INFMGR("infoMgrsetCommon: ENTER onFinish=%p, onCancel=%p",
               (void*)onFinish, (void*)onCancel);

    LOG_INFMGR("infoMgrsetCommon: resetting finish context");

    memset(&infoFinishCtx, 0, sizeof(InfoFinishCtx));

    infoFinishCtx.onFinish = onFinish;
    infoFinishCtx.onCancel = onCancel;
    infoFinishCtx.done     = infoDoneCommon;

    LOG_INFMGR("infoMgrsetCommon: context configured, ctx=%p",
               (void*)&infoFinishCtx);

    LOG_INFMGR("infoMgrsetCommon: common done callback registered");

    LOG_INFMGR("infoMgrsetCommon: EXIT");
}

/* --------------------------------------------------------------------------
 * UI Cleanup
 * -------------------------------------------------------------------------- */

static void closeCurrentInfo(void) {
    LOG_INFMGR("closeCurrentInfo: ENTER mode=%s(%d)",
               infoModeStr(__infomgr.mode), (int)__infomgr.mode);

    if (__infomgr.mode == INFO_MODE_NORMAL) {

        LOG_INFMGR("closeCurrentInfo: hiding normal info page");

        infoPage()->hide();

        LOG_INFMGR("closeCurrentInfo: normal info page hidden");

    } else if (__infomgr.mode == INFO_MODE_DEV_INFO) {

        LOG_INFMGR("closeCurrentInfo: device info page=%p", (void*)devInfoPage);

        if (devInfoPage) {

            LOG_INFMGR("closeCurrentInfo: hiding device info page");

            ui_dev_info_hide(devInfoPage);

            LOG_INFMGR("closeCurrentInfo: destroying device info page");

            ui_dev_info_destroy(devInfoPage);

            devInfoPage = NULL;

            LOG_INFMGR("closeCurrentInfo: device info page destroyed");

        } else {
            LOG_ERROR("closeCurrentInfo: device info page is NULL");
        }

    } else if (__infomgr.mode == INFO_MODE_DIGITAL_REC) {

        LOG_INFMGR("closeCurrentInfo: hiding digital receipt");

        hideDigitalRec();

        LOG_INFMGR("closeCurrentInfo: digital receipt hidden");

    } else if (__infomgr.mode == INFO_MODE_SHIFT) {

        LOG_INFMGR("closeCurrentInfo: shift menu=%p", (void*)shiftMenu);

        if (shiftMenu) {

            LOG_INFMGR("closeCurrentInfo: destroying shift menu");

            ui_shift_destroy(shiftMenu);

            shiftMenu = NULL;

            LOG_INFMGR("closeCurrentInfo: shift menu destroyed");

        } else {
            LOG_ERROR("closeCurrentInfo: shift menu is NULL");
        }

    } else {
        LOG_ERROR("closeCurrentInfo: unsupported mode=%d", (int)__infomgr.mode);
    }

    LOG_INFMGR("closeCurrentInfo: EXIT");
}

/* --------------------------------------------------------------------------
 * Finish Callback Dispatcher
 * -------------------------------------------------------------------------- */

static void notifyDone(InfoResult result) {
    LOG_INFMGR("notifyDone: ENTER result=%s(%d), mode=%s",
               infoResultStr(result), (int)result, infoModeStr(__infomgr.mode));

    if (__infomgr.finishCtx.done) {

        LOG_INFMGR("notifyDone: invoking done callback, userData=%p",
                   __infomgr.finishCtx.userData);

        __infomgr.finishCtx.done(result, __infomgr.finishCtx.userData);

        LOG_INFMGR("notifyDone: done callback returned");

    } else {
        LOG_INFMGR("notifyDone: no done callback registered");
    }

    LOG_INFMGR("notifyDone: EXIT");
}

/* --------------------------------------------------------------------------
 * Keypad Event Handler
 * -------------------------------------------------------------------------- */

STATE_DEF_HANDLE(InfoMgr, KeypadEvent) {
    InfoResult res;

    LOG_INFMGR("InfoMgr::KeypadEvent: ENTER key=%d, mode=%s(%d)", (int)ev->key,
               infoModeStr(__infomgr.mode), (int)__infomgr.mode);

    if (ev->key == KEY_ENTER) {

        LOG_INFMGR("InfoMgr::KeypadEvent: ENTER key pressed");

        res = INFO_RES_FINISH;

    } else if (ev->key == KEY_ESC) {

        LOG_INFMGR("InfoMgr::KeypadEvent: ESC key pressed");

        res = INFO_RES_CANCEL;

    } else {

        LOG_INFMGR("InfoMgr::KeypadEvent: ignoring unsupported key=%d",
                   (int)ev->key);

        LOG_INFMGR("InfoMgr::KeypadEvent: EXIT (ignored)");

        return;
    }

    LOG_INFMGR("InfoMgr::KeypadEvent: result=%s(%d)", infoResultStr(res),
               (int)res);

    LOG_INFMGR("InfoMgr::KeypadEvent: closing current information UI");

    closeCurrentInfo();

    LOG_INFMGR("InfoMgr::KeypadEvent: notifying completion");

    notifyDone(res);

    LOG_INFMGR("InfoMgr::KeypadEvent: EXIT");
}

/* --------------------------------------------------------------------------
 * Timeout Event Handler
 * -------------------------------------------------------------------------- */

STATE_DEF_HANDLE(InfoMgr, TimeOutEvent) {
    LOG_INFMGR("InfoMgr::TimeOutEvent: ENTER mode=%s(%d), timeout=%lu ms",
               infoModeStr(__infomgr.mode), (int)__infomgr.mode,
               (unsigned long)__infomgr.timeout);

    LOG_INFMGR("InfoMgr::TimeOutEvent: information timeout expired");

    LOG_INFMGR("InfoMgr::TimeOutEvent: closing current information UI");

    closeCurrentInfo();

    LOG_INFMGR("InfoMgr::TimeOutEvent: notifying TIMEOUT result");

    notifyDone(INFO_RES_TIMEOUT);

    LOG_INFMGR("InfoMgr::TimeOutEvent: EXIT");
}

/* --------------------------------------------------------------------------
 * Normal Information
 * -------------------------------------------------------------------------- */

static void run(InfoType_t type, InfoFinishCtx* ctx, const char* title,
                const char* body) {
    LOG_INFMGR("InfoMgr::run: ENTER type=%d, ctx=%p", (int)type, (void*)ctx);

    if (!ctx) {
        LOG_ERROR("InfoMgr::run: finish context is NULL");
        LOG_INFMGR("InfoMgr::run: EXIT (failed)");
        return;
    }

    LOG_INFMGR("InfoMgr::run: title=%s, body=%s", title ? "provided" : "NULL",
               body ? "provided" : "NULL");

    LOG_INFMGR("InfoMgr::run: changing mode from %s to NORMAL",
               infoModeStr(__infomgr.mode));

    __infomgr.finishCtx = *ctx;
    __infomgr.mode      = INFO_MODE_NORMAL;

    LOG_INFMGR("InfoMgr::run: finish context copied, callback=%s, userData=%p",
               ctx->done ? "registered" : "NULL", ctx->userData);

    LOG_INFMGR("InfoMgr::run: setting information page data");

    infoPage()->setData(type, title, body);

    LOG_INFMGR("InfoMgr::run: transitioning to InfoMgr state=%p",
               (void*)__infomgr.state);

    SM_GOTO(__infomgr.state);

    LOG_INFMGR("InfoMgr::run: showing information page");

    infoPage()->show();

    LOG_INFMGR("InfoMgr::run: information page shown");

    __infomgr.timeout = INFO_TIMEOUT;

    LOG_INFMGR("InfoMgr::run: timeout configured to %lu ms",
               (unsigned long)__infomgr.timeout);

    LOG_INFMGR("InfoMgr::run: clearing status bar information");

    statusBar()->setInfo("");

    LOG_INFMGR("InfoMgr::run: starting state timeout");

    OOP_CALL(__infomgr.state, setTimeOut, __infomgr.timeout);

    LOG_INFMGR("InfoMgr::run: EXIT");
}

/* --------------------------------------------------------------------------
 * Device Information
 * -------------------------------------------------------------------------- */

static void runDevInfo(InfoFinishCtx* ctx) {
    LOG_INFMGR("InfoMgr::runDevInfo: ENTER ctx=%p", (void*)ctx);

    if (!ctx) {
        LOG_ERROR("InfoMgr::runDevInfo: finish context is NULL");
        LOG_INFMGR("InfoMgr::runDevInfo: EXIT (failed)");
        return;
    }

    LOG_INFMGR("InfoMgr::runDevInfo: creating device information page");

    devInfoPage = ui_dev_info_create();

    if (!devInfoPage) {
        LOG_ERROR("InfoMgr::runDevInfo: failed to create device info page");
        LOG_INFMGR("InfoMgr::runDevInfo: EXIT (failed)");
        return;
    }

    LOG_INFMGR("InfoMgr::runDevInfo: device information page created, obj=%p",
               (void*)devInfoPage);

    LOG_INFMGR("InfoMgr::runDevInfo: changing mode from %s to DEV_INFO",
               infoModeStr(__infomgr.mode));

    __infomgr.finishCtx = *ctx;
    __infomgr.mode      = INFO_MODE_DEV_INFO;

    LOG_INFMGR("InfoMgr::runDevInfo: context copied, callback=%s, userData=%p",
               ctx->done ? "registered" : "NULL", ctx->userData);

    LOG_INFMGR("InfoMgr::runDevInfo: showing device information page");

    ui_dev_info_show(devInfoPage);

    LOG_INFMGR("InfoMgr::runDevInfo: device information page shown");

    LOG_INFMGR("InfoMgr::runDevInfo: transitioning to InfoMgr state=%p",
               (void*)__infomgr.state);

    SM_GOTO(__infomgr.state);

    LOG_INFMGR("InfoMgr::runDevInfo: EXIT");
}

/* --------------------------------------------------------------------------
 * Digital Receipt
 * -------------------------------------------------------------------------- */

static void runDigitalReceipt(InfoFinishCtx* ctx, TxnData* txnData) {
    LOG_INFMGR("InfoMgr::runDigitalReceipt: ENTER ctx=%p, txnData=%p",
               (void*)ctx, (void*)txnData);

    if (!ctx || !txnData) {
        LOG_ERROR("InfoMgr::runDigitalReceipt: invalid parameters, ctx=%p, "
                  "txnData=%p",
                  (void*)ctx, (void*)txnData);

        LOG_INFMGR("InfoMgr::runDigitalReceipt: EXIT (failed)");

        return;
    }

    LOG_INFMGR(
        "InfoMgr::runDigitalReceipt: changing mode from %s to DIGITAL_REC",
        infoModeStr(__infomgr.mode));

    __infomgr.finishCtx = *ctx;
    __infomgr.mode      = INFO_MODE_DIGITAL_REC;

    LOG_INFMGR(
        "InfoMgr::runDigitalReceipt: context copied, callback=%s, userData=%p",
        ctx->done ? "registered" : "NULL", ctx->userData);

    LOG_INFMGR("InfoMgr::runDigitalReceipt: transaction data validated");

    LOG_INFMGR("InfoMgr::runDigitalReceipt: showing digital receipt");

    showDigitalRec(txnData);

    LOG_INFMGR("InfoMgr::runDigitalReceipt: showDigitalRec returned");

    SM_GOTO(__infomgr.state);

    LOG_INFMGR("InfoMgr::runDigitalReceipt: EXIT");
}

/* --------------------------------------------------------------------------
 * Shift Information
 * -------------------------------------------------------------------------- */

static void runShift(InfoFinishCtx* ctx, ShiftInfoCtx_t shiftCtx) {
    LOG_INFMGR("InfoMgr::runShift: ENTER ctx=%p, shiftIdx=%d", (void*)ctx,
               (int)shiftCtx.shiftIdx);

    if (!ctx) {
        LOG_ERROR("InfoMgr::runShift: finish context is NULL");
        LOG_INFMGR("InfoMgr::runShift: EXIT (failed)");
        return;
    }

    LOG_INFMGR("InfoMgr::runShift: creating shift menu");

    shiftMenu = ui_shift_create(disp()->screen);

    if (!shiftMenu) {
        LOG_ERROR("InfoMgr::runShift: failed to create shift menu");
        LOG_INFMGR("InfoMgr::runShift: EXIT (failed)");
        return;
    }

    LOG_INFMGR("InfoMgr::runShift: shift menu created, obj=%p",
               (void*)shiftMenu);

    LOG_INFMGR("InfoMgr::runShift: changing mode from %s to SHIFT",
               infoModeStr(__infomgr.mode));

    __infomgr.finishCtx = *ctx;
    __infomgr.mode      = INFO_MODE_SHIFT;

    LOG_INFMGR("InfoMgr::runShift: context copied, callback=%s, userData=%p",
               ctx->done ? "registered" : "NULL", ctx->userData);

    LOG_INFMGR("InfoMgr::runShift: showing shift menu, shiftIdx=%d",
               (int)shiftCtx.shiftIdx);

    ui_shift_show(shiftMenu, shiftCtx.shiftIdx, shiftCtx.startDate,
                  shiftCtx.endDate, shiftCtx.startDateAlign,
                  shiftCtx.endDateAlign);

    LOG_INFMGR("InfoMgr::runShift: shift menu shown");

    LOG_INFMGR("InfoMgr::runShift: transitioning to InfoMgr state=%p",
               (void*)__infomgr.state);

    SM_GOTO(__infomgr.state);

    LOG_INFMGR("InfoMgr::runShift: EXIT");
}

/* --------------------------------------------------------------------------
 * Constructor
 * -------------------------------------------------------------------------- */

OOP_CTOR(InfoMgr) {
    LOG_INFMGR("InfoMgr::CTOR: ENTER self=%p", (void*)self);

    LOG_INFMGR("InfoMgr::CTOR: allocating state, size=%lu bytes",
               (unsigned long)sizeof(State));

    self->state = MEM_ALLOC(sizeof(State));

    if (!self->state) {
        LOG_ERROR("InfoMgr::CTOR: failed to allocate state");
    }

    LOG_INFMGR("InfoMgr::CTOR: allocated state=%p", (void*)self->state);

    LOG_INFMGR("InfoMgr::CTOR: initializing state object");

    OOP_CALL_CTOR(State, self->state, NULL, "");

    LOG_INFMGR("InfoMgr::CTOR: state object initialized");

    LOG_INFMGR("InfoMgr::CTOR: registering manager methods");

    self->run               = run;
    self->runDevInfo        = runDevInfo;
    self->runDigitalReceipt = runDigitalReceipt;
    self->runShift          = runShift;

    LOG_INFMGR("InfoMgr::CTOR: registering state event handlers");

    self->state->vtable.handleKeypad = STATE_HANDLE(InfoMgr, KeypadEvent);

    self->state->vtable.handleTimeout = STATE_HANDLE(InfoMgr, TimeOutEvent);

    LOG_INFMGR("InfoMgr::CTOR: initialization completed, self=%p, state=%p",
               (void*)self, (void*)self->state);

    LOG_INFMGR("InfoMgr::CTOR: EXIT");
}

/* --------------------------------------------------------------------------
 * Singleton Accessor
 * -------------------------------------------------------------------------- */

InfoMgr* infoMgr() {
    CALL_ONCE(OOP_CALL_CTOR(InfoMgr, &__infomgr););

    return &__infomgr;
}