#include "rkiSession.h"
#include "rkiTxnCtx.h"
#include "txnDef.h"
#include "logger.h"
#include "common.h"
#include "rki.h"

#include <string.h>

typedef enum {
    RKI_SESSION_READY = 0,
    RKI_SESSION_RUNNING,
    RKI_SESSION_FINISHING
} RkiSessionState;

typedef struct {
    const TxnMgrCfg* cfg;

    RkiState requiredState;
    RkiState successState;

} RkiSessionTxn;

static const RkiSessionTxn sequence[] = {
    {&masterKeyInjectionTxnCfg, RKI_STATE_STARTED, RKI_STATE_KEYS_DERIVED},
    {&masterKeyConfirmationTxnCfg, RKI_STATE_KEYS_DERIVED,
     RKI_STATE_MASTER_CONFIRMED},
    {&workingKeyExchangeTxnCfg, RKI_STATE_MASTER_CONFIRMED,
     RKI_STATE_COMPLETED}};

#define RKI_TXN_COUNT (sizeof(sequence) / sizeof(sequence[0]))

typedef struct {
    RkiSessionState state;

    size_t index;

    RkiTxnContext context;

    RkiSessionDone done;

    RkiSessionReport report;

} RkiSession;

static RkiSession* session = NULL;

/******************************************************************
 *                       Memory management
 ******************************************************************/

static void freeSession(void) {

    if (!session)
        return;

    rkiDeinit(&session->context);

    rkiTxnClear(&session->context);

    MEM_FREE(session);

    session = NULL;
}

static bool releaseSession(void) {
    if (!session)
        return true;

    /*
     * Never free the session while TxnMgr
     * still references its context.
     */
    if (!txnMgrRelease(&session->context))
        return false;

    freeSession();

    return true;
}

/******************************************************************
 *                       Session completion
 ******************************************************************/

static void finish(RkiSessionError error, TxnMgrStep step, int code) {
    if (!session)
        return;

    session->report.error = error;

    session->report.txnType = sequence[session->index].cfg->txnFlowCfg->type;

    session->report.step = step;
    session->report.code = code;

    session->state = RKI_SESSION_FINISHING;
}

/******************************************************************
 *                       Transaction callbacks
 ******************************************************************/

static void onTxnSuccess(void) {
    if (!session || session->state != RKI_SESSION_RUNNING)
        return;

    if (session->context.state != sequence[session->index].successState) {

        LOG_ERROR("RKI: unexpected security state");

        finish(RKI_SESSION_ERR_INVALID_STATE, txnMgr()->completedStep,
               TXN_MGR_RESP_NONE);

        return;
    }

    if (session->index + 1u >= RKI_TXN_COUNT) {

        finish(RKI_SESSION_ERR_NONE, txnMgr()->completedStep, ERR_OK);

        return;
    }

    ++session->index;

    session->state = RKI_SESSION_READY;
}

static void onTxnFailure(TxnMgrStep step, int code) {
    if (!session || session->state != RKI_SESSION_RUNNING)
        return;

    finish(RKI_SESSION_ERR_TRANSACTION, step, code);
}

/******************************************************************
 *                       Session initialization
 ******************************************************************/

bool rkiSessionStart(RkiSessionDone done) {
    TxnMgr*              mgr;
    const TxnFlowConfig* flowCfg;
    Error_t              err;
    bool                 hasPending;
    size_t               i;

    if (session)
        return false;

    mgr = txnMgr();

    /*
     * Validate configurations before allocating memory.
     */
    for (i = 0u; i < RKI_TXN_COUNT; ++i) {

        flowCfg = sequence[i].cfg->txnFlowCfg;

        if (!flowCfg || !flowCfg->build || !flowCfg->parse ||
            flowCfg->needSettlement) {

            LOG_ERROR("RKI: invalid flow configuration");

            return false;
        }
    }

    /*
     * Allocate session runtime.
     */
    session = MEM_ALLOC(sizeof(RkiSession));

    if (!session) {
        LOG_ERROR("RKI: session allocation failed");
        return false;
    }

    memset(session, 0, sizeof(RkiSession));

    rkiTxnInit(&session->context);

    err = rkiInit(&session->context);

    if (err != ERR_OK) {

        LOG_ERROR("RKI: initialization failed rc=%d", (int)err);

        freeSession();

        return false;
    }

    /*
     * Reserve transaction manager.
     */
    if (!txnMgrReserve(&session->context)) {

        LOG_ERROR("RKI: transaction manager busy");

        freeSession();

        return false;
    }

    /*
     * Check for unresolved financial transactions.
     */
    hasPending = false;

    err = mgr->pendingCheck(&hasPending);

    if (err != ERR_OK || hasPending) {

        LOG_ERROR("RKI: pending recovery unresolved");

        /*
         * The session has not been accepted.
         * Do not notify the completion callback.
         */
        session->done = NULL;

        finish(RKI_SESSION_ERR_RUN_REJECTED, TXN_STEP_IDLE,
               err != ERR_OK ? err : ERR_NOK);

        /*
         * If immediate release fails, process()
         * will attempt finalization again.
         */
        releaseSession();

        return false;
    }

    session->index = 0u;
    session->done  = done;
    session->state = RKI_SESSION_READY;

    LOG_TXN("RKI: session started");

    return true;
}

/******************************************************************
 *                       Session processing
 ******************************************************************/

void rkiSessionProcess(void) {
    TxnMgrCfg        cfg;
    RkiSessionDone   done;
    RkiSessionReport report;

    if (!session)
        return;

    switch (session->state) {

    case RKI_SESSION_READY:

        if (session->context.state != sequence[session->index].requiredState) {

            finish(RKI_SESSION_ERR_INVALID_STATE, TXN_STEP_IDLE,
                   TXN_MGR_RESP_NONE);

            return;
        }

        cfg = *sequence[session->index].cfg;

        cfg.onSuccess = onTxnSuccess;
        cfg.onFailure = onTxnFailure;

        session->state = RKI_SESSION_RUNNING;

        if (!txnMgrRunReserved(&cfg, &session->context)) {

            if (session && session->state == RKI_SESSION_RUNNING) {

                finish(RKI_SESSION_ERR_RUN_REJECTED, TXN_STEP_IDLE,
                       TXN_MGR_RESP_NONE);
            }
        }

        return;

    case RKI_SESSION_FINISHING:

        /*
         * Copy completion information before
         * releasing the allocated memory.
         */
        report = session->report;
        done   = session->done;

        if (!releaseSession())
            return;

        LOG_TXN("RKI: session finished; error=%d", (int)report.error);

        if (done)
            done(&report);

        return;

    case RKI_SESSION_RUNNING:
    default:
        return;
    }
}

/******************************************************************
 *                       Session status
 ******************************************************************/

bool rkiSessionIsActive(void) { return session != NULL; }