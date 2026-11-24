/*
 * Shared pending recovery engine for TXN_STEP_PENDING and runPending().
 * See README.md for the small txnMgr.h / txnMgr.c integration changes.
 *
 * Entry points and callbacks must be serialized on the application thread.
 * TxnFlow must release transport resources before its terminal callback and
 * must not deliver old events after a flow is reused. A generation counter
 * below protects synchronous reentrancy, not recycled transport callbacks.
 */
#include "txnMgr.h"
#include "logger.h"
#include "storage/storage.h"
#include "settings/settings.h"
#include "utility/alphabetic.h"

#include <stdint.h>
#include <stddef.h>
#include <string.h>

#ifndef ARRAY_COUNT
#define ARRAY_COUNT(a) (sizeof(a) / sizeof((a)[0]))
#endif

#define RECOVERY_TXN_DATA_ADDR "/mtd0/txn_rec"
#define TAG_PENDING_TXN        0x0501

extern const TxnFlowConfig settlementTxnFlowCfg;
extern const TxnFlowConfig reverseTxnFlowCfg;
extern uint64_t            operationId;

static TxnFlowConfig recoveryCfg;
static TxnData       recoveryData;
static char          recoveryIp[32];

/* Keep original identifiers separate from the outgoing recovery request. */
static TxnData recoveryOriginal;
static bool    recoveryHasOriginal;

typedef enum {
    RECOVERY_OWNER_NONE = 0,
    RECOVERY_OWNER_STEP,
    RECOVERY_OWNER_STANDALONE
} RecoveryOwner;

static RecoveryOwner  recoveryOwner;
static TxnPendingDone standaloneDone;
static void*          standaloneUserData;

/* Never reset recoveryRunId during a normal manager reset/run. */
static uint64_t recoveryRunId;
static uint64_t recoveryMainOperationId;

void settleDone(TxnFlow* flow, const TxnFlowStatus* status);
void reverseDone(TxnFlow* flow, const TxnFlowStatus* status);

/******************************************************************
 *                  Pending transaction persistence
 ******************************************************************/

/*
 * Recovery uses separate storage from the new transaction.
 *
 * __txnMgr.data and __txnMgr.flow belong to the new operation.
 * pendingData and recoveryFlow belong to the older operation.
 */
TxnData pendingData;
TxnFlow recoveryFlow;

/* True while either the pending step or standalone recovery owns this record.
 */
bool recoveryActive;

bool recoveryNotified;

static const DataDescriptor pendingTxnDsc[] = {
    DSC_BIN_ID(TAG_PENDING_TXN, pendingData)};

void complete(TxnMgrResult result, TxnMgrError err, TxnFlowStatus* status);

bool pendingRequired(const TxnData* data) {
    return data && (data->status == TXN_STATUS_PENDING_REVERSE ||
                    data->status == TXN_STATUS_PENDING_SETTLEMENT);
}

/*
 * Load the persisted record.
 *
 * Storage errors must not be interpreted as "nothing pending".
 * No caller may inspect pendingData after a failed load.
 */
static Error_t loadPendingRecord(void) {
    LOG_TXN("TxnMgr: loading pending record");
    TxnData previous = pendingData;
    Error_t err = storage()->load(pendingTxnDsc, ARRAY_COUNT(pendingTxnDsc),
                                  RECOVERY_TXN_DATA_ADDR);
    if (err != ERR_OK) {
        LOG_TXN("TxnMgr: pendingLoad failed; storage code=%d", (int)err);
        /* A failed load may have partially changed descriptor destinations. */
        pendingData = previous;
    }
    /* TODO: Map only a documented NOT_FOUND result to first-boot creation.
     * Do not treat malformed/corrupt data or IO failure as an empty record.
     * Validate stored enum/status values using the complete TxnStatus enum.
     */
    LOG_TXN("TxnMgr: pendingLoad finished; code=%d", (int)err);
    return err;
}

/* Public reads cannot replace the record while recovery owns it. */
Error_t pendingLoad(void) {
    if (recoveryActive) {
        LOG_TXN("TxnMgr: pendingLoad rejected; recovery active");
        return ERR_NOK;
    }
    return loadPendingRecord();
}

/*
 * Persist a complete record.
 *
 * Restore the in-memory record if saving fails.
 * Atomicity of the on-disk write remains the storage layer's
 * responsibility.
 */
static Error_t savePendingRecord(const TxnData* data) {
    if (!data) {
        LOG_TXN("TxnMgr: pendingSave rejected: null data");
        return ERR_NOK;
    }

    LOG_TXN("TxnMgr: saving pending record; status=%d", (int)data->status);
    TxnData previous = pendingData;

    pendingData = *data;

    Error_t err = storage()->save(pendingTxnDsc, ARRAY_COUNT(pendingTxnDsc),
                                  RECOVERY_TXN_DATA_ADDR);

    if (err != ERR_OK) {
        LOG_TXN("TxnMgr: pendingSave failed; storage code=%d", (int)err);
        pendingData = previous;
    }

    LOG_TXN("TxnMgr: pendingSave finished; code=%d", (int)err);
    return err;
}

/* Recovery completion uses savePendingRecord() while holding ownership. */
Error_t pendingSave(const TxnData* data) {
    if (recoveryActive) {
        LOG_TXN("TxnMgr: pendingSave rejected; recovery active");
        return ERR_NOK;
    }
    return savePendingRecord(data);
}

/*
 * Store a transaction with a new recovery status.
 *
 * Update the caller's status only after persistence succeeds.
 * Do not overwrite the record while recovery is in progress.
 */
Error_t pendingUpdate(TxnStatus status, TxnData* data) {
    if (!data || recoveryActive) {
        LOG_TXN("TxnMgr: pendingUpdate rejected by argument/recovery guard");
        return ERR_NOK;
    }

    LOG_TXN("TxnMgr: updating pending status=%d", (int)status);
    TxnData updated = *data;
    updated.status  = status;

    Error_t err = pendingSave(&updated);

    if (err == ERR_OK) {
        data->status = status;
    }

    LOG_TXN("TxnMgr: pendingUpdate finished; code=%d", (int)err);
    return err;
}

/*
 * Record a new transaction requiring reversal if communication
 * does not reach the appropriate final outcome.
 *
 * Call only after the pending step has resolved the older record.
 */
Error_t pendingNew(TxnData* data) {
    if (!data || recoveryActive) {
        LOG_TXN("TxnMgr: pendingNew rejected by argument/recovery guard");
        return ERR_NOK;
    }

    /* Never replace an unresolved older record, even if a caller skipped
     * TXN_STEP_PENDING or supplied an inconsistent flow configuration. */
    Error_t err = pendingLoad();
    if (err != ERR_OK) {
        LOG_TXN("TxnMgr: pendingNew failed; storage code=%d", (int)err);
        return err;
    }
    if (pendingRequired(&pendingData)) {
        LOG_TXN("TxnMgr: refusing to overwrite unresolved pending record");
        return ERR_NOK;
    }
    return pendingUpdate(TXN_STATUS_PENDING_REVERSE, data);
}

/*
 * Change only the status of the persisted record.
 *
 * Load first so a status change cannot accidentally save an
 * uninitialized or stale transaction after a restart.
 */
Error_t pendingMark(TxnStatus status) {
    if (recoveryActive) {
        LOG_TXN("TxnMgr: pendingMark rejected: recovery active");
        return ERR_NOK;
    }

    Error_t err = pendingLoad();

    if (err != ERR_OK) {
        LOG_TXN("TxnMgr: pendingMark failed; storage code=%d", (int)err);
        return err;
    }

    LOG_TXN("TxnMgr: marking pending status=%d", (int)status);
    TxnData updated = pendingData;
    updated.status  = status;

    return pendingSave(&updated);
}

/*
 * Explicitly clear the recovery record.
 *
 * Use only when the application knows recovery is no longer needed.
 * Never reset merely because recovery communication failed.
 */
Error_t pendingReset(void) {
    LOG_TXN("TxnMgr: pending reset requested");
    if (recoveryActive) {
        LOG_TXN("TxnMgr: pendingReset rejected: recovery active");
        return ERR_NOK;
    }

    TxnData empty = {0};

    return pendingSave(&empty);
}

/*
 * Check persisted recovery state without starting communication.
 *
 * The boolean output is valid only when ERR_OK is returned.
 */
Error_t pendingCheck(bool* hasPending) {
    if (!hasPending) {
        LOG_TXN("TxnMgr: pendingCheck rejected by argument/recovery guard");
        return ERR_NOK;
    }

    *hasPending = false;

    if (recoveryActive) {
        LOG_TXN("TxnMgr: pendingCheck rejected by argument/recovery guard");
        return ERR_NOK;
    }

    Error_t err = pendingLoad();

    if (err != ERR_OK) {
        LOG_TXN("TxnMgr: pendingCheck failed; storage code=%d", (int)err);
        return err;
    }

    *hasPending = pendingRequired(&pendingData);

    LOG_TXN("TxnMgr: pending check complete; required=%d", (int)*hasPending);
    return ERR_OK;
}

/******************************************************************
 *                       Recovery ownership
 ******************************************************************/

static bool ownsPendingStep(void) {
    TxnMgr* mgr = txnMgr();
    return mgr->active && mgr->stepStarted && mgr->step == TXN_STEP_PENDING &&
           recoveryMainOperationId == operationId;
}

/*
 * Snapshot the report before releasing ownership. The callback can start
 * another run immediately without changing the report it is reading.
 * Do not access shared recovery state after invoking application code.
 */
static void finishRecovery(TxnPendingResult result, TxnMgrError err,
                           Error_t storageError, const TxnFlowStatus* status) {
    if (!recoveryActive) {
        return;
    }

    RecoveryOwner owner     = recoveryOwner;
    bool stepStillOwned     = owner == RECOVERY_OWNER_STEP && ownsPendingStep();
    TxnPendingDone done     = standaloneDone;
    void*          userData = standaloneUserData;

    TxnPendingReport report = {0};
    report.result           = result;
    report.err              = err;
    report.storageError     = storageError;
    report.hasData          = recoveryHasOriginal;
    if (report.hasData) {
        report.data = recoveryOriginal;
    }
    report.hasFlowStatus = status != NULL;
    report.flowStatus    = (TxnFlowStatus){.result = TXN_FLOW_FAILED,
                                           .stage  = TXN_STAGE_IDLE,
                                           .code   = TXN_MGR_RESP_NONE};
    if (status) {
        report.flowStatus = *status;
    }

    LOG_TXN("TxnMgr: recovery finished; owner=%d, result=%d, error=%d, "
            "storage=%d",
            (int)owner, (int)result, (int)err, (int)storageError);

    recoveryNotified    = true;
    recoveryActive      = false;
    recoveryOwner       = RECOVERY_OWNER_NONE;
    standaloneDone      = NULL;
    standaloneUserData  = NULL;
    recoveryHasOriginal = false;

    if (owner == RECOVERY_OWNER_STEP) {
        if (!stepStillOwned) {
            LOG_TXN("TxnMgr: recovery owner changed; ignoring step result");
            return;
        }

        if (result == TXN_PENDING_RESULT_EMPTY ||
            result == TXN_PENDING_RESULT_SUCCESS) {
            /* Never copy the old transaction's response into new txn data. */
            txnMgr()->next();
        } else {
            complete(TXN_MGR_RESULT_FAILURE, err,
                     report.hasFlowStatus ? &report.flowStatus : NULL);
        }
        return;
    }

    if (owner == RECOVERY_OWNER_STANDALONE && done) {
        done(&report, userData);
    }
}

static bool rejectRecovery(RecoveryOwner owner, TxnPendingDone done,
                           void* userData, TxnMgrError err) {
    LOG_TXN("TxnMgr: recovery request rejected; owner=%d, error=%d", (int)owner,
            (int)err);

    if (owner == RECOVERY_OWNER_STEP) {
        complete(TXN_MGR_RESULT_FAILURE, err, NULL);
    } else if (done) {
        TxnPendingReport report = {0};
        report.result           = TXN_PENDING_RESULT_REJECTED;
        report.err              = err;
        report.storageError     = ERR_OK;
        report.flowStatus       = (TxnFlowStatus){.result = TXN_FLOW_FAILED,
                                                  .stage  = TXN_STAGE_IDLE,
                                                  .code   = TXN_MGR_RESP_NONE};
        done(&report, userData);
    }
    return false;
}

static bool isRecoveryCompletion(const TxnFlow* flow) {
    if (flow != &recoveryFlow || !recoveryActive) {
        return false;
    }
    if (recoveryOwner == RECOVERY_OWNER_STANDALONE) {
        return true;
    }
    return recoveryOwner == RECOVERY_OWNER_STEP && ownsPendingStep();
}

/******************************************************************
 *                       Recovery completion
 ******************************************************************/

static void recoveryDone(TxnFlow* flow, const TxnFlowStatus* status,
                         TxnStatus expectedStatus, TxnStatus completedStatus) {
    if (!isRecoveryCompletion(flow)) {
        LOG_TXN("TxnMgr: ignoring unexpected recovery completion");
        return;
    }

    if (!status) {
        finishRecovery(TXN_PENDING_RESULT_FAILURE, TXN_MGR_ERR_PENDING_FLOW,
                       ERR_OK, NULL);
        return;
    }

    if (!recoveryHasOriginal || recoveryOriginal.status != expectedStatus) {
        LOG_TXN("TxnMgr: recovery callback does not match stored operation");
        finishRecovery(TXN_PENDING_RESULT_FAILURE, TXN_MGR_ERR_PENDING_FLOW,
                       ERR_OK, status);
        return;
    }

    LOG_TXN("TxnMgr: recovery response; result=%d, stage=%d, code=%d",
            (int)status->result, (int)status->stage, status->code);

    if (status->result != TXN_FLOW_SUCCESS) {
        /* Leave the pending record unchanged for a later attempt. */
        finishRecovery(TXN_PENDING_RESULT_FAILURE,
                       status->result == TXN_FLOW_TIMEOUT
                           ? TXN_MGR_ERR_TIMEOUT
                           : TXN_MGR_ERR_PENDING_FLOW,
                       ERR_OK, status);
        return;
    }

    if (status->code != RESP_CODE_SUCESS) {
        finishRecovery(TXN_PENDING_RESULT_FAILURE, TXN_MGR_ERR_RESP_CODE,
                       ERR_OK, status);
        return;
    }

    /* Persist the original payment with only its recovery status changed. */
    TxnData completed = recoveryOriginal;
    completed.status  = completedStatus;
    Error_t err       = savePendingRecord(&completed);
    if (err != ERR_OK) {
        finishRecovery(TXN_PENDING_RESULT_FAILURE, TXN_MGR_ERR_PENDING_SAVE,
                       err, status);
        return;
    }

    recoveryOriginal = completed;
    finishRecovery(TXN_PENDING_RESULT_SUCCESS, TXN_MGR_ERR_NONE, ERR_OK,
                   status);
}

void settleDone(TxnFlow* flow, const TxnFlowStatus* status) {
    recoveryDone(flow, status, TXN_STATUS_PENDING_SETTLEMENT,
                 TXN_STATUS_APPROVED);
}

void reverseDone(TxnFlow* flow, const TxnFlowStatus* status) {
    recoveryDone(flow, status, TXN_STATUS_PENDING_REVERSE, TXN_STATUS_REVERSED);
}

/******************************************************************
 *                        Shared startup
 ******************************************************************/

static bool startRecovery(RecoveryOwner owner, TxnPendingDone done,
                          void* userData) {
    if (recoveryActive) {
        return rejectRecovery(owner, done, userData, TXN_MGR_ERR_RECOVERY_BUSY);
    }
    if (recoveryFlow.tx || recoveryFlow.stage != TXN_STAGE_IDLE) {
        return rejectRecovery(owner, done, userData,
                              TXN_MGR_ERR_RECOVERY_FLOW_BUSY);
    }
    if (recoveryRunId == UINT64_MAX) {
        return rejectRecovery(owner, done, userData,
                              TXN_MGR_ERR_OPERATION_ID_EXHAUSTED);
    }

    ++recoveryRunId;
    recoveryMainOperationId = operationId;
    recoveryOwner           = owner;
    standaloneDone          = done;
    standaloneUserData      = userData;
    recoveryHasOriginal     = false;
    recoveryNotified        = false;
    recoveryActive          = true;

    LOG_TXN("TxnMgr: recovery accepted; owner=%d, id=%llu", (int)owner,
            (unsigned long long)recoveryRunId);

    /* Internal load while holding exclusive recovery ownership. */
    Error_t err = loadPendingRecord();
    if (err != ERR_OK) {
        finishRecovery(TXN_PENDING_RESULT_FAILURE, TXN_MGR_ERR_PENDING_LOAD,
                       err, NULL);
        return true;
    }

    if (!pendingRequired(&pendingData)) {
        LOG_TXN("TxnMgr: no pending transaction");
        finishRecovery(TXN_PENDING_RESULT_EMPTY, TXN_MGR_ERR_NONE, ERR_OK,
                       NULL);
        return true;
    }

    recoveryOriginal    = pendingData;
    recoveryHasOriginal = true;

    bool reverse = recoveryOriginal.status == TXN_STATUS_PENDING_REVERSE;
    const TxnFlowConfig* cfg =
        reverse ? &reverseTxnFlowCfg : &settlementTxnFlowCfg;
    LOG_TXN("TxnMgr: starting pending %s", reverse ? "reversal" : "settlement");

    recoveryCfg            = *cfg;
    recoveryCfg.done       = reverse ? reverseDone : settleDone;
    recoveryCfg.beforeSend = NULL;
    recoveryCfg.compose    = NULL;

    if (!txnFlowPrepare(&recoveryFlow, NULL, &recoveryCfg)) {
        finishRecovery(TXN_PENDING_RESULT_FAILURE, TXN_MGR_ERR_PENDING_PREPARE,
                       ERR_OK, NULL);
        return true;
    }

    recoveryData              = recoveryOriginal;
    recoveryData.core.mti     = cfg->mti;
    recoveryData.core.txnType = cfg->type;
    /* Preserve processing code and original identifiers as in your module.
     * Apply any protocol-specific outgoing recovery fields in its builder. */
    recoveryFlow.data = &recoveryData;

    normalizeIp(settings()->server.mainServerIp, recoveryIp,
                sizeof(recoveryIp));

    /* Capture a recovery-specific ID: standalone runs do not change
     * operationId. */
    uint64_t startedId = recoveryRunId;
    bool     started   = txnFlowConnect(&recoveryFlow, recoveryIp,
                                        settings()->server.mainServerPort);

    /* A synchronous callback can finish and start a new standalone recovery. */
    if (!started && recoveryActive && recoveryRunId == startedId &&
        !recoveryNotified) {
        LOG_TXN("TxnMgr: recovery start failed without completion callback");
        finishRecovery(TXN_PENDING_RESULT_FAILURE, TXN_MGR_ERR_PENDING_FLOW,
                       ERR_OK, NULL);
    }
    return true;
}

/* Internal target of txnMgr()->runPending(), after the manager's busy checks.
 */
bool txnPendingStart(TxnPendingDone done, void* userData) {
    if (txnMgr()->active) {
        return rejectRecovery(RECOVERY_OWNER_STANDALONE, done, userData,
                              TXN_MGR_ERR_BUSY);
    }
    return startRecovery(RECOVERY_OWNER_STANDALONE, done, userData);
}

/* Existing step-map entry: resolve the old record, then advance the new txn. */
void checkPending(void) {
    TxnMgr* mgr = txnMgr();
    if (!mgr->active || !mgr->stepStarted || mgr->step != TXN_STEP_PENDING) {
        LOG_TXN("TxnMgr: ignoring pending step outside active transaction");
        return;
    }
    if (recoveryActive) {
        LOG_TXN("TxnMgr: pending recovery already in progress");
        return;
    }
    (void)startRecovery(RECOVERY_OWNER_STEP, NULL, NULL);
}
