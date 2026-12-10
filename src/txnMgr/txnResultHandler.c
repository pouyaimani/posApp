#include "txnMgr.h"

#include "logger.h"
#include "infoMgr/infoMgr.h"
#include "phrases/phrases.h"
#include "states/states.h"
#include "ui/infoPage.h"
#include "receipt/receiptTemplates.h"
#include "record/txnRecs.h"
#include "deviceCheck/deviceCheck.h"
#include "printer/printer.h"

/******************************************************************
 *                      Communication messages
 ******************************************************************/

typedef struct {
    TxnFlowStage stage;
    Phrases_t    phrase;
} StageMessage;

static const StageMessage stageMessages[] = {
    {TXN_STAGE_CONNECTING, PHRASE_CONNECTION_ERR},
    {TXN_STAGE_SENDING, PHRASE_SENDING_DATA_ERR},
    {TXN_STAGE_RECEIVING, PHRASE_RECEIVING_DATA_ERR},
    {TXN_STAGE_PARSING, PHRASE_PARSE_ERROR}};
/*
 * Choose a message from the flow status.
 * A timeout takes precedence over the communication stage.
 */
static Phrases_t communicationMessage(const TxnFlowStatus* st) {
    if (!st) {
        return PHRASE_CONNECTION_ERR;
    }

    if (st->result == TXN_FLOW_TIMEOUT) {
        return PHRASE_TIME_OUT;
    }

    for (size_t i = 0; i < ARRAY_COUNT(stageMessages); ++i) {
        if (stageMessages[i].stage == st->stage) {
            return stageMessages[i].phrase;
        }
    }

    return PHRASE_CONNECTION_ERR;
}

/******************************************************************
 *                         Result display
 ******************************************************************/

/*
 * Keep result arguments alive after the completion callback returns.
 *
 * TxnFlowStatus may originate from a local variable in TxnFlow's
 * completion function. The result screen must not retain that pointer.
 *
 * These snapshots remain valid until the next showTransactionResult().
 * TxnFlowConfig is a shallow copy: referenced field arrays and other
 * configuration targets must retain their normal application lifetime.
 */
static TxnFlowConfig resultCfg;
static TxnFlowStatus resultStatus;
static ReceiptData   receiptData;

static void showFailure(const char* body, InfoDone cb) {
    memset(&infoFinishCtx, 0, sizeof(InfoFinishCtx));
    infoFinishCtx.done = cb;

    infoMgr()->run(INFO_ERROR, &infoFinishCtx,
                   phraseGetDef(PHRASE_UNSUCCESSFUL_OPERATION),
                   body ? body : "");
}

static int8_t printResult() {
    receiptData.type          = DOC_TXN;
    receiptData.headerApplied = true;
    Receipt  rec;
    Result_t res = buildReceipt(&rec, &receiptData);
    RETURN_VALUE_IF_NOT(res.err, ERR_DSC_OK, ;, false);
    res = OOP_CALL(&rec, flush);
    LOG_VALUE_IF_NOT(res.err, ERR_DSC_OK, ;);
    OOP_CALL(&rec, destroy);
    return true;
}

static void pendDone(const TxnPendingReport* report, void* userData) {
    InfoDone done = (InfoDone)userData;
    if (done) {
        done(1, &resultStatus);
    }
}

static void digitalRecDone(InfoResult res, void* arg) {
    if (res == INFO_RES_FINISH) {
        printResult();
    }
    txnMgr()->handlePended(pendDone, arg);
}

static void onNonDigitalRecSuccess(InfoResult res, void* arg) {
    InfoDone done = (InfoDone)arg;
    if (done) {
        done(res, &resultStatus);
    }
    printResult();
}

/*
 * Display approval or a host decline for the current transaction.
 * Return false if the information required by the result screen
 * is unavailable.
 */
static bool showTransactionResult(const TxnFlowStatus* st, const TxnData* data,
                                  InfoDone onDone, bool digitalRec,
                                  bool forcePrint) {
    TxnMgr* mgr = txnMgr();

    if (!st || !data || !mgr->config.txnFlowCfg) {
        LOG_TXN("TxnResult: cannot show transaction result; "
                "status=%d, data=%d, config=%d",
                st != NULL, data != NULL, mgr->config.txnFlowCfg != NULL);

        return false;
    }
    LOG_TXN("Digital receipt: amount = %llu", data->core.amount);
    memcpy(&receiptData.txn, data, sizeof(TxnData));
    resultStatus = *st;
    resultCfg    = *mgr->config.txnFlowCfg;

    memset(&infoFinishCtx, 0, sizeof(InfoFinishCtx));
    if (digitalRec) {
        infoFinishCtx.done     = digitalRecDone;
        infoFinishCtx.userData = onDone;
        infoMgr()->runDigitalReceipt(&infoFinishCtx, data);
        return true;
    }
    DEFINE_STRING(dsc, 128);
    if (st->code != 0) {
        getResponseCode(st->code, dsc, sizeof(dsc));
    }
    if (st->code == 0) {
        infoFinishCtx.done     = onNonDigitalRecSuccess;
        infoFinishCtx.userData = onDone;
        infoMgr()->run(INFO_SUCCESS, &infoFinishCtx,
                       phraseGetDef(PHRASE_SUCCESSFUL_TXN), "");
        return true;
    } else {
        infoFinishCtx.done     = onDone;
        infoFinishCtx.userData = st;
        infoMgr()->run(INFO_ERROR, &infoFinishCtx,
                       phraseGetDef(PHRASE_UNSUCCESSFUL_OPERATION), dsc);
        return true;
    }
    return true;
}

/******************************************************************
 *                         Start rejection
 ******************************************************************/

static Phrases_t printerMessage(DeviceCheckResult check) {
    switch (check.status) {
    case DEV_CHECK_STAT_BUSY:
        return PHRASE_PRINTER_BUSY;

    case DEV_CHECK_STAT_NOT_READY:
        switch ((PrinterStatus_t)check.detail) {
        case PRNT_STAT_NO_PAPER:
            return PHRASE_PRINTER_CHECK_PAPER;

        case PRNT_STAT_OVER_HEAT:
            return PHRASE_PRINTER_OVERHEAT;

        default:
            break;
        }
        break;

    case DEV_CHECK_STAT_NOT_SUPPORTED:
        return PHRASE_PRINTER_NOT_SUPPORTED;

    default:
        break;
    }

    return PHRASE_PRINTER_NOT_READY;
}

static void handleRejected(TxnResultHandle handle) {
    LOG_TXN("TxnResult: transaction start rejected; error=%d", (int)handle.err);

    /*
     * Do not interrupt an existing transaction.
     */
    if (txnMgr()->active) {
        LOG_TXN("TxnResult: preserving active transaction after rejection");
        return;
    }

    Phrases_t phrase = PHRASE_TXN_REJECTED;

    switch (handle.err) {
    case TXN_MGR_ERR_PRINTER_NOT_READY:
        phrase = printerMessage(handle.deviceCheck);
        break;

    default:
        break;
    }

    showFailure(phraseGetDef(phrase), handle.onDone);
}

/******************************************************************
 *                         Failed operation
 ******************************************************************/

static void handleFailure(TxnResultHandle handle) {
    LOG_TXN("TxnResult: failure; step=%d, error=%d, flow=%d, code=%d",
            (int)handle.step, (int)handle.err,
            handle.flowStatus ? (int)handle.flowStatus->result : -1,
            handle.flowStatus ? handle.flowStatus->code : TXN_MGR_RESP_NONE);

    /*
     * Cancellation is a user action. Return to idle without an
     * unsuccessful-operation screen.
     */
    if (handle.err == TXN_MGR_ERR_CANCELED) {
        LOG_TXN("TxnResult: transaction canceled");
        showFailure(phraseGetDef(PHRASE_TXN_CANCELLED), handle.onDone);
        return;
    }

    if (handle.err == TXN_MGR_ERR_TIMEOUT) {
        showFailure(phraseGetDef(PHRASE_TIME_OUT), handle.onDone);
        return;
    }

    if (handle.err == TXN_MGR_ERR_COMMUNICATION) {
        showFailure(phraseGetDef(communicationMessage(handle.flowStatus)),
                    handle.onDone);
        return;
    }

    if (handle.err == TXN_MGR_ERR_RESP_CODE) {
        /*
         * Recovery responses belong to the older transaction.
         * Do not show them using the new transaction's configuration
         * or its partially collected input data.
         */
        if (handle.step == TXN_STEP_PENDING) {
            LOG_TXN("TxnResult: recovery host response rejected; code=%d",
                    handle.flowStatus ? handle.flowStatus->code
                                      : TXN_MGR_RESP_NONE);

            showFailure(phraseGetDef(PHRASE_PENDED_TXN_FAILURE), handle.onDone);
            return;
        }

        /*
         * A host response is meaningful only after successful parsing.
         * Missing or inconsistent result data falls back to an error.
         */
        if (handle.step == TXN_STEP_COMMUNICATION && handle.flowStatus &&
            handle.flowStatus->result == TXN_FLOW_SUCCESS &&
            handle.flowStatus->code != RESP_CODE_SUCESS &&
            showTransactionResult(handle.flowStatus, handle.data, handle.onDone,
                                  handle.digitalRec, handle.forcePrint)) {
            return;
        }

        LOG_TXN("TxnResult: invalid host-decline completion context");
        showFailure("", handle.onDone);
        return;
    }

    if (handle.step == TXN_STEP_PENDING) {
        /*
         * Covers recovery loading, preparation, persistence, and
         * processing failures without presenting a new-transaction
         * result.
         */
        showFailure(phraseGetDef(PHRASE_PENDED_TXN_FAILURE), handle.onDone);
        return;
    }

    if (handle.err == TXN_MGR_ERR_PENDING_SAVE && handle.flowStatus &&
        handle.flowStatus->result == TXN_FLOW_SUCCESS &&
        handle.flowStatus->code == RESP_CODE_SUCESS) {
        /*
         * The host approved, but local persistence failed.
         * Do not present an ordinary decline or encourage a retry.
         *
         * TODO:
         * Add a dedicated phrase explaining:
         * "Host approved; local processing failed. Check transaction
         * status before attempting another payment."
         */
        LOG_TXN("TxnResult: host approved but local persistence failed");

        showFailure("", handle.onDone);
        return;
    }

    /*
     * TODO:
     * Add dedicated messages for invalid input, unsupported steps,
     * and other local errors as the phrase catalog is extended.
     */
    showFailure("", handle.onDone);
}

/******************************************************************
 *                         Public callback
 ******************************************************************/
void txnResultHandle(TxnResultHandle handle) {
    LOG_TXN("TxnResult: completion; result=%d, step=%d, error=%d",
            (int)handle.result, (int)handle.step, (int)handle.err);

    if (handle.result == TXN_MGR_RESULT_REJECT) {
        handleRejected(handle);
        return;
    }
    if (handle.result == TXN_MGR_RESULT_SUCCESS) {
        /*
         * Guard against contradictory completion information.
         * This manager's successful sequences end in communication.
         */
        if (handle.err != TXN_MGR_ERR_NONE ||
            (handle.step != TXN_STEP_COMMUNICATION &&
             handle.step != TXN_STEP_SETTLEMENT) ||
            !handle.data || !handle.flowStatus ||
            handle.flowStatus->result != TXN_FLOW_SUCCESS ||
            handle.flowStatus->code != RESP_CODE_SUCESS) {
            LOG_TXN("TxnResult: inconsistent success notification");
            showFailure("", handle.onDone);
            return;
        }
        if (handle.store) {
            Result_t res = txnrecord()->insert(handle.data);
            if (res.err != ERR_DSC_OK) {
                LOG_TXN("Inserting transaction to database is failed error = "
                        " % d "
                        "detail code = %d",
                        res.err, res.detail.db);
            } else {
                LOG_TXN(
                    "Inserting transaction to database is successfully done.");
            }
        }

        LOG_TXN("TxnResult: displaying approved transaction");

        if (!showTransactionResult(handle.flowStatus, handle.data,
                                   handle.onDone, handle.digitalRec,
                                   handle.forcePrint)) {
            showFailure("", handle.onDone);
        }

        return;
    }

    if (handle.result == TXN_MGR_RESULT_FAILURE &&
        handle.step == TXN_STEP_SETTLEMENT) {
        if (!showTransactionResult(handle.flowStatus, handle.data,
                                   handle.onDone, true, handle.forcePrint)) {
            showFailure("", handle.onDone);
        }
        return;
    }

    if (handle.result == TXN_MGR_RESULT_FAILURE) {
        handleFailure(handle);
        return;
    }

    /* NONE and RUNNING are not terminal completion notifications. */
    LOG_TXN("TxnResult: ignoring nonterminal result=%d", (int)handle.result);
}