#include "pinMgr.h"

#include <stddef.h>
#include <string.h>

#include "logger.h"

/*
 * Trace policy:
 * - LOG_PINMGR reports workflow transitions, failures and final result codes.
 * - NEVER log PIN text, PIN buffers, actual entered PIN length, keys,
 *   credential-store data, or callback userData.
 * - Avoid tracing polling (isActive) and secret-wiping loops.
 */

typedef enum {
    PIN_OP_NONE,
    PIN_OP_COLLECT,
    PIN_OP_VERIFY,
    PIN_OP_CHANGE
} PinOperation;

typedef enum {
    PIN_STEP_CURRENT = 0,
    PIN_STEP_NEW     = 1,
    PIN_STEP_CONFIRM = 2,
    PIN_STEP_COUNT   = 3
} PinStep;

typedef enum {
    PIN_CAPTURE_OK,
    PIN_CAPTURE_TOO_SHORT,
    PIN_CAPTURE_ERROR
} PinCaptureResult;

typedef struct {
    bool         active;
    PinOperation operation;
    PinStep      step;
    InputCfg     config[PIN_STEP_COUNT];
    PinMgrVerify verify;
    void*        verifyData;
    PinMgrUpdate update;
    void*        updateData;
    PinMgrDone   done;
    void*        userData;
    char         newPin[PIN_MGR_MAX_LEN + 1U];
    uint16_t     newPinLen;
} PinSession;

static PinSession session;

/* Stable callback identities let us discard stale callbacks from prior steps.
 */
static unsigned char stepToken[PIN_STEP_COUNT];

static void wipeSecret(void* buffer, size_t length) {
    volatile unsigned char* ptr = (volatile unsigned char*)buffer;
    while (length--) {
        *ptr++ = 0;
    }
}

static bool isActive(void) { return session.active; }

static bool validConfig(const InputCfg* cfg) {
    if (!cfg) {
        LOG_PINMGR("pinMgr.validConfig: rejected, configuration is NULL");
        return false;
    }

    if (cfg->type != INPUT_TYPE_KEYPAD || cfg->minLen == 0U ||
        cfg->maxLen > PIN_MGR_MAX_LEN || cfg->minLen > cfg->maxLen) {
        LOG_PINMGR("pinMgr.validConfig: rejected, type=%d, minLen=%u, "
                   "maxLen=%u (permitted max=%u)",
                   (int)cfg->type, (unsigned)cfg->minLen, (unsigned)cfg->maxLen,
                   (unsigned)PIN_MGR_MAX_LEN);
        return false;
    }

    return true;
}

/* Equal-time byte comparison up to the fixed application PIN limit. */
static bool equalPin(const char* a, uint16_t aLen, const char* b,
                     uint16_t bLen) {
    unsigned int difference = (unsigned int)(aLen ^ bLen);
    uint16_t     i;
    for (i = 0U; i < PIN_MGR_MAX_LEN; ++i) {
        difference |= (unsigned int)((unsigned char)a[i] ^ (unsigned char)b[i]);
    }
    return difference == 0U;
}

/** Snapshot callback data, erase session including pending PIN, then notify. */
static void endSession(PinMgrResult result, const char* rawPin,
                       uint16_t rawLen) {
    PinMgrDone done;
    void*      userData;
    InputMgr*  input;

    if (!session.active) {
        LOG_PINMGR("pinMgr.endSession: ignored, session already inactive; "
                   "result=%d",
                   (int)result);
        return;
    }

    LOG_PINMGR("pinMgr.endSession: finishing; operation=%d step=%d result=%d "
               "hasCallback=%d",
               (int)session.operation, (int)session.step, (int)result,
               (int)(session.done != NULL));
    done     = session.done;
    userData = session.userData;

    /* InputMgr.finish() has stopped the provider before calling us. */
    input = inmgr();
    if (input && input->reset) {
        LOG_PINMGR("pinMgr.endSession: resetting keypad input buffers");
        input->reset(INPUT_TYPE_KEYPAD);
    } else {
        LOG_PINMGR("pinMgr.endSession: keypad reset unavailable");
    }
    wipeSecret(&session, sizeof(session));
    LOG_PINMGR("pinMgr.endSession: session state and pending PIN cleared");

    /* Only the legacy unverified run() may expose a PIN to its callback. */
    if (done) {
        LOG_PINMGR("pinMgr.endSession: invoking application completion; "
                   "result=%d",
                   (int)result);
        done(result, rawPin, rawLen, userData);
        LOG_PINMGR("pinMgr.endSession: application completion returned");
    } else {
        LOG_PINMGR("pinMgr.endSession: no completion callback registered");
    }
}

static void onInputDone(InputResult result, void* userData);
static void onInputTimeout(InputResult result, void* userData);

/** Start one input step, optionally displaying a length error while retrying.
 * The application-required minimum is enforced in PinMgr after submission.
 */
static bool beginStep(PinStep step, bool lengthRetry) {
    InputMgr* input;
    InputCfg  request;
    bool      accepted;

    if (!session.active || (unsigned)step >= PIN_STEP_COUNT) {
        LOG_PINMGR("pinMgr.beginStep: rejected; active=%d requestedStep=%d",
                   (int)session.active, (int)step);
        return false;
    }

    LOG_PINMGR("pinMgr.beginStep: preparing input; operation=%d step=%d",
               (int)session.operation, (int)step);
    input = inmgr();
    if (!input || !input->run || !input->reset) {
        LOG_PINMGR("pinMgr.beginStep: rejected, InputMgr or required method "
                   "unavailable; hasMgr=%d hasRun=%d hasReset=%d",
                   (int)(input != NULL),
                   (int)(input != NULL && input->run != NULL),
                   (int)(input != NULL && input->reset != NULL));
        return false;
    }

    request = session.config[step];
    /* Permit short submissions to reach onInputDone(), even if the keypad
     * controller normally blocks confirmation below InputCfg.minLen.
     * Keep the original minimum in session.config for validation here.
     */
    request.minLen = 0U;
    if (lengthRetry) {
        request.info = PIN_MGR_LENGTH_ERROR_TEXT;
        LOG_PINMGR(
            "pinMgr.beginStep: retrying same step after PIN length error; "
            "step=%d",
            (int)step);
    }
    request.tocb   = onInputTimeout;
    request.cbData = &stepToken[step];
    session.step   = step;

    /* `run` returns acceptance, not an asynchronous PIN result. */
    LOG_PINMGR("pinMgr.beginStep: starting InputMgr; step=%d", (int)step);
    accepted = input->run(&request, onInputDone, &stepToken[step]);
    /* The input provider may have completed synchronously during run(). */
    LOG_PINMGR("pinMgr.beginStep: InputMgr returned; step=%d accepted=%d",
               (int)step, (int)accepted);
    return accepted;
}

/** Copy bounded raw input before InputMgr's buffers are reset. */
static PinCaptureResult snapshotPin(char* out, uint16_t* length) {
    InputMgr*       input = inmgr();
    const char*     raw   = input ? input->input : NULL;
    const InputCfg* cfg   = &session.config[session.step];
    uint16_t        count = 0U;

    *length = 0U;
    if (!raw) {
        LOG_PINMGR("pinMgr.snapshotPin: failed, input buffer unavailable");
        return PIN_CAPTURE_ERROR;
    }
    while (count < cfg->maxLen && raw[count] != '\0') {
        out[count] = raw[count];
        ++count;
    }
    out[count] = '\0';
    if (raw[count] != '\0') {
        LOG_PINMGR("pinMgr.snapshotPin: rejected, input exceeds maximum; "
                   "step=%d",
                   (int)session.step);
        wipeSecret(out, PIN_MGR_MAX_LEN + 1U);
        return PIN_CAPTURE_ERROR;
    }
    if (count < cfg->minLen) {
        LOG_PINMGR("pinMgr.snapshotPin: PIN length below required minimum; "
                   "step=%d",
                   (int)session.step);
        wipeSecret(out, PIN_MGR_MAX_LEN + 1U);
        return PIN_CAPTURE_TOO_SHORT;
    }
    *length = count;
    LOG_PINMGR("pinMgr.snapshotPin: completed, bounded PIN captured; step=%d "
               "(contents redacted)",
               (int)session.step);
    return PIN_CAPTURE_OK;
}

static bool matchesCurrentStep(void* cbData) {
    return session.active && (unsigned)session.step < PIN_STEP_COUNT &&
           cbData == &stepToken[session.step];
}

static void onInputDone(InputResult result, void* userData) {
    char             entered[PIN_MGR_MAX_LEN + 1U] = {0};
    uint16_t         length                        = 0U;
    InputMgr*        input;
    PinCaptureResult captured;

    LOG_PINMGR("pinMgr.onInputDone: callback received; result=%d active=%d "
               "operation=%d step=%d",
               (int)result, (int)session.active, (int)session.operation,
               (int)session.step);

    if (!matchesCurrentStep(userData)) {
        LOG_PINMGR("pinMgr.onInputDone: ignored, callback does not match "
                   "active step");
        return;
    }
    if (result != INPUT_RES_FINISHED) {
        LOG_PINMGR("pinMgr.onInputDone: input ended without PIN; result=%d",
                   (int)result);
        endSession(result == INPUT_RES_CANCELED ? PIN_MGR_CANCELED
                                                : PIN_MGR_ERROR,
                   NULL, 0U);
        return;
    }
    captured = snapshotPin(entered, &length);

    /* Wipe controller PIN before retrying or invoking application callbacks. */
    input = inmgr();
    if (input && input->reset) {
        LOG_PINMGR("pinMgr.onInputDone: clearing InputMgr keypad buffer");
        input->reset(INPUT_TYPE_KEYPAD);
    }
    if (captured == PIN_CAPTURE_TOO_SHORT) {
        PinStep step = session.step;
        LOG_PINMGR("pinMgr.onInputDone: showing length error and restarting "
                   "current step=%d",
                   (int)step);
        wipeSecret(entered, sizeof(entered));
        if (!beginStep(step, true) && session.active) {
            LOG_PINMGR("pinMgr.onInputDone: failed to restart short-PIN step");
            endSession(PIN_MGR_ERROR, NULL, 0U);
        }
        return;
    }
    if (captured != PIN_CAPTURE_OK) {
        LOG_PINMGR("pinMgr.onInputDone: failed to capture completed PIN");
        endSession(PIN_MGR_ERROR, NULL, 0U);
        wipeSecret(entered, sizeof(entered));
        return;
    }

    if (session.operation == PIN_OP_COLLECT) {
        LOG_PINMGR("pinMgr.onInputDone: raw PIN collection complete; "
                   "returning PIN_MGR_FINISHED");
        endSession(PIN_MGR_FINISHED, entered, length);
    } else if (session.operation == PIN_OP_VERIFY) {
        LOG_PINMGR("pinMgr.onInputDone: invoking application PIN verifier");
        const bool valid = session.verify &&
                           session.verify(entered, length, session.verifyData);
        LOG_PINMGR("pinMgr.onInputDone: verification completed; valid=%d",
                   (int)valid);
        endSession(valid ? PIN_MGR_VALID : PIN_MGR_INVALID, NULL, 0U);
    } else if (session.operation == PIN_OP_CHANGE) {
        switch (session.step) {
        case PIN_STEP_CURRENT:
            LOG_PINMGR("pinMgr.changePin: step 1/3, verifying current PIN");
            if (!session.verify ||
                !session.verify(entered, length, session.verifyData)) {
                LOG_PINMGR("pinMgr.changePin: current PIN rejected");
                endSession(PIN_MGR_INVALID, NULL, 0U);
            } else if (!beginStep(PIN_STEP_NEW, false) && session.active) {
                LOG_PINMGR("pinMgr.changePin: failed to start step 2/3");
                endSession(PIN_MGR_ERROR, NULL, 0U);
            } else {
                LOG_PINMGR("pinMgr.changePin: current PIN accepted; "
                           "next-step start requested");
            }
            break;

        case PIN_STEP_NEW:
            LOG_PINMGR("pinMgr.changePin: step 2/3, saving pending new PIN "
                       "in temporary session buffer");
            memcpy(session.newPin, entered, (size_t)length);
            session.newPin[length] = '\0';
            session.newPinLen      = length;
            if (!beginStep(PIN_STEP_CONFIRM, false) && session.active) {
                LOG_PINMGR("pinMgr.changePin: failed to start step 3/3");
                endSession(PIN_MGR_ERROR, NULL, 0U);
            } else {
                LOG_PINMGR("pinMgr.changePin: confirmation step requested");
            }
            break;

        case PIN_STEP_CONFIRM:
            LOG_PINMGR("pinMgr.changePin: step 3/3, comparing new PIN entries");
            if (!equalPin(session.newPin, session.newPinLen, entered, length)) {
                LOG_PINMGR("pinMgr.changePin: confirmation mismatch");
                endSession(PIN_MGR_MISMATCH, NULL, 0U);
            } else {
                LOG_PINMGR("pinMgr.changePin: confirmation matched; "
                           "invoking application PIN update");
                const bool saved =
                    session.update &&
                    session.update(entered, length, session.updateData);
                LOG_PINMGR("pinMgr.changePin: application PIN update "
                           "completed; saved=%d",
                           (int)saved);
                endSession(saved ? PIN_MGR_CHANGED : PIN_MGR_UPDATE_FAILED,
                           NULL, 0U);
            }
            break;

        default:
            LOG_PINMGR("pinMgr.onInputDone: unexpected change-PIN step=%d",
                       (int)session.step);
            endSession(PIN_MGR_ERROR, NULL, 0U);
            break;
        }
    } else {
        LOG_PINMGR("pinMgr.onInputDone: invalid operation=%d",
                   (int)session.operation);
        endSession(PIN_MGR_ERROR, NULL, 0U);
    }
    wipeSecret(entered, sizeof(entered));
    LOG_PINMGR("pinMgr.onInputDone: temporary entered PIN buffer cleared");
}

static void onInputTimeout(InputResult result, void* userData) {
    LOG_PINMGR("pinMgr.onInputTimeout: callback received; inputResult=%d "
               "active=%d step=%d",
               (int)result, (int)session.active, (int)session.step);
    if (matchesCurrentStep(userData)) {
        LOG_PINMGR("pinMgr.onInputTimeout: terminating workflow with timeout");
        endSession(PIN_MGR_TIMEOUT, NULL, 0U);
    } else {
        LOG_PINMGR("pinMgr.onInputTimeout: ignored stale/inactive callback");
    }
}

static void abandonRejectedStart(void) {
    /* Initial InputMgr.run() was rejected: no completion callback. */
    if (session.active) {
        LOG_PINMGR("pinMgr.abandonRejectedStart: start rejected; "
                   "discarding workflow without completion callback");
        wipeSecret(&session, sizeof(session));
    } else {
        LOG_PINMGR("pinMgr.abandonRejectedStart: session already completed "
                   "during InputMgr startup");
    }
}

static bool runCommon(const InputCfg* cfg, PinMgrVerify verify,
                      void* verifyData, PinMgrDone done, void* userData) {
    bool accepted;

    LOG_PINMGR("pinMgr.runCommon: requested; mode=%d active=%d "
               "hasDone=%d",
               verify ? (int)PIN_OP_VERIFY : (int)PIN_OP_COLLECT,
               (int)session.active, (int)(done != NULL));
    if (session.active) {
        LOG_PINMGR("pinMgr.runCommon: rejected, manager already busy");
        return false;
    }
    if (!validConfig(cfg) || !done || !inmgr()) {
        LOG_PINMGR("pinMgr.runCommon: rejected, invalid configuration, "
                   "missing callback or InputMgr unavailable");
        return false;
    }
    wipeSecret(&session, sizeof(session));
    session.operation                = verify ? PIN_OP_VERIFY : PIN_OP_COLLECT;
    session.config[PIN_STEP_CURRENT] = *cfg;
    session.verify                   = verify;
    session.verifyData               = verifyData;
    session.done                     = done;
    session.userData                 = userData;
    session.active                   = true;

    LOG_PINMGR(
        "pinMgr.runCommon: workflow accepted locally; starting PIN entry");
    accepted = beginStep(PIN_STEP_CURRENT, false);
    if (!accepted) {
        LOG_PINMGR("pinMgr.runCommon: initial step rejected by InputMgr");
        abandonRejectedStart();
    } else {
        LOG_PINMGR("pinMgr.runCommon: initial step accepted by InputMgr");
    }
    return accepted;
}

static bool run(const InputCfg* cfg, PinMgrDone done, void* userData) {
    LOG_PINMGR("pinMgr.run: request for unverified PIN collection");
    return runCommon(cfg, NULL, NULL, done, userData);
}

static bool runVerified(const InputCfg* cfg, PinMgrVerify verify,
                        void* verifyData, PinMgrDone done, void* userData) {
    LOG_PINMGR("pinMgr.runVerified: request for PIN verification");
    if (!verify) {
        LOG_PINMGR("pinMgr.runVerified: rejected, verifier is NULL");
        return false;
    }
    return runCommon(cfg, verify, verifyData, done, userData);
}

static bool changePin(const PinMgrChangeCfg* cfg, PinMgrVerify verifyCurrent,
                      void* verifyData, PinMgrUpdate update, void* updateData,
                      PinMgrDone done, void* userData) {
    bool accepted;

    LOG_PINMGR("pinMgr.changePin: requested, active=%d hasConfig=%d "
               "hasVerify=%d hasUpdate=%d hasDone=%d",
               (int)session.active, (int)(cfg != NULL),
               (int)(verifyCurrent != NULL), (int)(update != NULL),
               (int)(done != NULL));
    if (session.active || !cfg || !verifyCurrent || !update || !done) {
        LOG_PINMGR("pinMgr.changePin: rejected, busy or missing argument");
        return false;
    }
    if (!validConfig(&cfg->current) || !validConfig(&cfg->newPin) ||
        !validConfig(&cfg->confirm)) {
        LOG_PINMGR("pinMgr.changePin: rejected, invalid stage configuration");
        return false;
    }
    if (cfg->newPin.minLen != cfg->confirm.minLen ||
        cfg->newPin.maxLen != cfg->confirm.maxLen) {
        LOG_PINMGR("pinMgr.changePin: rejected, new and confirm PIN "
                   "restrictions differ");
        return false;
    }
    if (!inmgr()) {
        LOG_PINMGR("pinMgr.changePin: rejected, InputMgr unavailable");
        return false;
    }
    wipeSecret(&session, sizeof(session));
    session.operation                = PIN_OP_CHANGE;
    session.config[PIN_STEP_CURRENT] = cfg->current;
    session.config[PIN_STEP_NEW]     = cfg->newPin;
    session.config[PIN_STEP_CONFIRM] = cfg->confirm;
    session.verify                   = verifyCurrent;
    session.verifyData               = verifyData;
    session.update                   = update;
    session.updateData               = updateData;
    session.done                     = done;
    session.userData                 = userData;
    session.active                   = true;

    LOG_PINMGR("pinMgr.changePin: workflow initialized; starting step 1/3");
    accepted = beginStep(PIN_STEP_CURRENT, false);
    if (!accepted) {
        LOG_PINMGR("pinMgr.changePin: initial step rejected by InputMgr");
        abandonRejectedStart();
    } else {
        LOG_PINMGR("pinMgr.changePin: initial step accepted by InputMgr");
    }
    return accepted;
}

PinMgr* pinMgr(void) {
    static PinMgr manager = {.run         = run,
                             .runVerified = runVerified,
                             .changePin   = changePin,
                             .isActive    = isActive};
    return &manager;
}
