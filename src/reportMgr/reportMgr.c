#include "reportMgr.h"

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "logger.h"
#include "sys/sys.h"
#include "record/txnRecs.h"
#include "receipt/receiptTemplates.h"
#include "utility/utility.h"

/** Request-local state: no report query flags or date fields are shared. */
typedef struct {
    ReceiptData*     data;
    ReportMgrResult* result;
    bool             singleReceipt;
    bool             callbackFailed;
} ReportRunCtx;

static ReportMgrResult makeResult(ReportMgrStatus status) {
    ReportMgrResult result;
    memset(&result, 0, sizeof(result));
    result.status        = status;
    result.cause         = ERR_DSC_OK;
    result.printerStatus = PRNT_STAT_READY;
    return result;
}

static void receiptError(ReportRunCtx* ctx, ErrorDsc_t cause) {
    ctx->callbackFailed = true;
    ctx->result->status = REPORT_MGR_RECEIPT_FAILED;
    ctx->result->cause  = cause;
    LOG_ERROR("reportMgr: receipt generation/printing failed, error=%d",
              (int)cause);
}

/** Build and immediately print a transaction receipt. */
static bool onTxn(const TxnData* txn, void* userData) {
    ReportRunCtx* ctx = (ReportRunCtx*)userData;
    if (ctx == NULL || ctx->result == NULL || ctx->data == NULL ||
        txn == NULL) {
        if (ctx != NULL) {
            receiptError(ctx, ERR_DSC_OK);
        }
        return false;
    }

    /* Do not rely on the query backend to limit returned rows for latest.
     * The query must still SORT newest-first for this to be correct. */
    if (ctx->singleReceipt && ctx->result->records != 0U) {
        return true;
    }

    logTxnCore(txn);
    memcpy(&ctx->data->txn, txn, sizeof(*txn));

    /* getReceiptBuilder() constructs a valid Receipt only on success.
     * This also lets us detect and clean up failed builder calls. */
    Receipt        receipt = {0};
    ReceiptBuilder builder = getReceiptBuilder(&receipt, ctx->data);
    if (builder == NULL) {
        receiptError(ctx, ERR_DSC_NOT_SUPPORTED);
        return false;
    }

    const int8_t buildStatus = builder(&receipt, ctx->data);
    if (buildStatus != ERR_OK) {
        LOG_ERROR("reportMgr: transaction builder failed, rc=%d",
                  (int)buildStatus);
        OOP_CALL(&receipt, destroy);
        /* The builder returns ERR_NOK, not ErrorDsc_t. The status communicates
         * the failure; cause stays OK unless a typed error exists. */
        receiptError(ctx, ERR_DSC_OK);
        return false;
    }

    const Result_t res = OOP_CALL(&receipt, flush);
    OOP_CALL(&receipt, destroy);
    if (res.err != ERR_DSC_OK) {
        receiptError(ctx, res.err);
        return false;
    }

    ctx->result->records++;
    ctx->result->receiptsPrinted++;
    return true;
}

typedef struct {
    ReportRunCtx    base;
    ReceiptElements elements;
} AggregateRunCtx;

/** Filter parameters must remain alive until select()/aggregate() completes. */
typedef struct {
    QueryDateTimeFilter period;
    TxnType             txnType;
    uint32_t            trace;
    uint64_t            refNum;
} ReportQueryArgs;

/** Append a row to the initialized detailed receipt. */
static bool onDetailRow(const TxnData* txn, void* userData) {
    AggregateRunCtx* ctx = (AggregateRunCtx*)userData;
    if (ctx == NULL || txn == NULL || ctx->base.data == NULL ||
        ctx->base.result == NULL || ctx->elements.builder == NULL) {
        if (ctx != NULL) {
            receiptError(&ctx->base, ERR_DSC_OK);
        }
        return false;
    }
    memcpy(&ctx->base.data->txn, txn, sizeof(*txn));
    const int8_t buildStatus =
        ctx->elements.builder(ctx->elements.receipt, ctx->elements.data);
    if (buildStatus != ERR_OK) {
        LOG_ERROR("reportMgr: detailed row builder failed, rc=%d",
                  (int)buildStatus);
        receiptError(&ctx->base, ERR_DSC_OK);
        return false;
    }
    ++ctx->base.result->records;
    return true;
}

/** Append aggregate rows to the initialized summary/daily receipt. */
static bool onSummaryRows(TxnType txnType, const AggDataSummary* agg,
                          void* userData) {
    AggregateRunCtx* ctx = (AggregateRunCtx*)userData;
    (void)txnType;
    if (ctx == NULL || agg == NULL || ctx->base.data == NULL ||
        ctx->base.result == NULL || ctx->elements.builder == NULL) {
        if (ctx != NULL) {
            receiptError(&ctx->base, ERR_DSC_OK);
        }
        return false;
    }

    if (agg->txnCount == 0U) {
        return true;
    }

    /* buildSumRepReceipt() treats its first call as header-only. Calling it
     * unconditionally for every callback would duplicate the prior body row. */
    if (!ctx->base.data->headerApplied) {
        const int8_t headerStatus =
            ctx->elements.builder(ctx->elements.receipt, ctx->elements.data);
        if (headerStatus != ERR_OK || !ctx->base.data->headerApplied) {
            LOG_ERROR("reportMgr: summary header builder failed, rc=%d",
                      (int)headerStatus);
            receiptError(&ctx->base, ERR_DSC_OK);
            return false;
        }
    }
    for (size_t i = 0; i < agg->txnCount; ++i) {
        const uint64_t count = agg->data[i].count;
        LOG_TRACE("reportMgr: type=%d, count=%llu, sum=%llu",
                  (int)agg->data[i].txn, (unsigned long long)count,
                  (unsigned long long)agg->data[i].sum);
        ctx->base.data->summaryBody.txnType = agg->data[i].txn;
        ctx->base.data->summaryBody.count   = count;
        ctx->base.data->summaryBody.amntSum = agg->data[i].sum;
        const int8_t rowStatus =
            ctx->elements.builder(ctx->elements.receipt, ctx->elements.data);
        if (rowStatus != ERR_OK) {
            LOG_ERROR("reportMgr: summary row builder failed, rc=%d",
                      (int)rowStatus);
            receiptError(&ctx->base, ERR_DSC_OK);
            return false;
        }
        ctx->base.result->records += count;
    }
    return true;
}

static ReportMgrStatus validateRequest(const ReportMgrRequest* req) {
    if (req == NULL) {
        return REPORT_MGR_INVALID_ARGUMENT;
    }
    switch (req->operation) {
    case REPORT_MGR_REPRINT_LATEST:
    case REPORT_MGR_REPRINT_TRACE:
    case REPORT_MGR_REPRINT_REF:
    case REPORT_MGR_DAILY:
        return REPORT_MGR_OK;
    case REPORT_MGR_REPRINT_TYPE:
        return (req->txnType != TXN_ALL) ? REPORT_MGR_OK
                                         : REPORT_MGR_INVALID_ARGUMENT;
    case REPORT_MGR_SUMMARY:
    case REPORT_MGR_DETAILED:
        if (compareDateTimeUint(req->period.fdate, req->period.ftime,
                                req->period.tdate, req->period.ttime) > 0) {
            return REPORT_MGR_INVALID_PERIOD;
        }
        return REPORT_MGR_OK;
    default:
        return REPORT_MGR_INVALID_ARGUMENT;
    }
}

/** Build an isolated TxnQuery operator using the existing query interface. */
static void configureQuery(const ReportMgrRequest* req, ReportQueryArgs* args,
                           TxnQueryFilter* filters, QueryOperator* op) {
    queryFilterClear(filters);
    switch (req->operation) {
    case REPORT_MGR_REPRINT_LATEST:
        queryFilterSet(filters, REP_FILTER_LATEST);
        break;
    case REPORT_MGR_REPRINT_TYPE:
        queryFilterSet(filters, REP_FILTER_TXN_TYPE);
        queryFilterSet(filters, REP_FILTER_LATEST);
        break;
    case REPORT_MGR_REPRINT_TRACE:
        queryFilterSet(filters, REP_FILTER_TRACE);
        queryFilterSet(filters, REP_FILTER_LATEST);
        break;
    case REPORT_MGR_REPRINT_REF:
        queryFilterSet(filters, REP_FILTER_REF_NUM);
        queryFilterSet(filters, REP_FILTER_LATEST);
        break;
    case REPORT_MGR_DAILY:
    case REPORT_MGR_SUMMARY:
        queryFilterSet(filters, REP_FILTER_DATE_TIME);
        break;
    case REPORT_MGR_DETAILED:
        queryFilterSet(filters, REP_FILTER_DATE_TIME);
        if (req->txnType != TXN_ALL) {
            queryFilterSet(filters, REP_FILTER_TXN_TYPE);
        }
        break;
    default:
        break;
    }

    /* applyFilter consults *filters before adding each condition. */
    applyFilter(REP_FILTER_DATE_TIME, *filters, op, &args->period);
    applyFilter(REP_FILTER_REF_NUM, *filters, op, &args->refNum);
    applyFilter(REP_FILTER_TRACE, *filters, op, &args->trace);
    applyFilter(REP_FILTER_TXN_TYPE, *filters, op, &args->txnType);
    applyFilter(REP_FILTER_LATEST, *filters, op, NULL);
}

static ErrorDsc_t runTxnReport(QueryOperator* op, ReceiptData* data,
                               ReportMgrResult* result, bool singleReceipt) {
    ReportRunCtx   ctx      = {.data           = data,
                               .result         = result,
                               .singleReceipt  = singleReceipt,
                               .callbackFailed = false};
    const Result_t dbResult = txnrecord()->select(op, onTxn, &ctx);
    if (ctx.callbackFailed) {
        return result->cause;
    }
    return dbResult.err;
}

static ErrorDsc_t runAggregateReport(QueryOperator*             op,
                                     const QueryDateTimeFilter* period,
                                     ReceiptData* data, ReportMgrResult* result,
                                     bool summary) {
    if (summary) {
        data->summaryHeader.dateFrom = period->fdate;
        data->summaryHeader.timeFrom = period->ftime;
        data->summaryHeader.dateTo   = period->tdate;
        data->summaryHeader.timeTo   = period->ttime;
        data->summaryHeader.dateNow  = OOP_CALL(sys(), getDate);
        data->summaryHeader.timeNow  = OOP_CALL(sys(), getTime);
    } else {
        data->detailedHeader.dateFrom = period->fdate;
        data->detailedHeader.timeFrom = period->ftime;
        data->detailedHeader.dateTo   = period->tdate;
        data->detailedHeader.timeTo   = period->ttime;
        data->detailedHeader.dateNow  = OOP_CALL(sys(), getDate);
        data->detailedHeader.timeNow  = OOP_CALL(sys(), getTime);
    }

    Receipt         receipt = {0};
    AggregateRunCtx ctx     = {0};
    ctx.base.data           = data;
    ctx.base.result         = result;
    ctx.elements.data       = data;
    ctx.elements.receipt    = &receipt;
    ctx.elements.builder    = getReceiptBuilder(&receipt, data);
    if (ctx.elements.builder == NULL) {
        result->status = REPORT_MGR_RECEIPT_FAILED;
        result->cause  = ERR_DSC_NOT_SUPPORTED;
        LOG_ERROR("reportMgr: report receipt builder unavailable or "
                  "initialization failed");
        return ERR_DSC_OK;
    }

    Result_t dbResult;
    if (summary) {
        dbResult = txnrecord()->aggregate(op, TXN_ALL, onSummaryRows, &ctx);
    } else {
        dbResult = txnrecord()->select(op, onDetailRow, &ctx);
    }

    /* Never flush an empty, uninitialized report document. */
    if (!ctx.base.callbackFailed && dbResult.err == ERR_DSC_OK &&
        result->records != 0U) {
        const int8_t footerStatus = OOP_CALL(&receipt, addFooter);
        if (footerStatus != ERR_OK) {
            LOG_ERROR("reportMgr: report footer failed, rc=%d",
                      (int)footerStatus);
            receiptError(&ctx.base, ERR_DSC_OK);
        } else {
            const Result_t flushResult = OOP_CALL(&receipt, flush);
            if (flushResult.err == ERR_DSC_OK) {
                result->receiptsPrinted = 1U;
            } else {
                receiptError(&ctx.base, flushResult.err);
            }
        }
    }
    OOP_CALL(&receipt, destroy);
    return dbResult.err;
}

ReportMgrResult reportMgrRun(const ReportMgrRequest* request) {
    ReportMgrResult out = makeResult(validateRequest(request));
    if (out.status != REPORT_MGR_OK) {
        LOG_ERROR("reportMgr: invalid request or reversed date range");
        return out;
    }

    out.printerStatus = OOP_CALL(printer(), getStatus, false);
    if (out.printerStatus != PRNT_STAT_READY) {
        out.status = REPORT_MGR_PRINTER_NOT_READY;
        LOG_ERROR("reportMgr: printer not ready, status=%d",
                  (int)out.printerStatus);
        OOP_CALL(printer(), close);
        return out;
    }

    ReportQueryArgs args = {0};
    args.period          = request->period;
    args.txnType         = request->txnType;
    args.refNum          = request->refNum;
    args.trace           = request->trace;
    if (request->operation == REPORT_MGR_DAILY) {
        const uint32_t today = OOP_CALL(sys(), getDate);
        memset(&args.period, 0, sizeof(args.period));
        args.period.fdate = today;
        args.period.tdate = today;
        args.period.ftime = 0U;
        args.period.ttime = 235959U;
    }

    ReceiptData recData = {0};
    const bool  summary = (request->operation == REPORT_MGR_DAILY ||
                           request->operation == REPORT_MGR_SUMMARY);
    const bool  detail  = (request->operation == REPORT_MGR_DETAILED);
    recData.type =
        summary ? (request->operation == REPORT_MGR_DAILY ? DOC_DAILY_REPORT
                                                          : DOC_SUMMARY_REPORT)
                : (detail ? DOC_DETAILED_REPORT : DOC_TXN);

    LOG_TRACE(
        "reportMgr: op=%d, txnType=%d, from=%lu/%lu, to=%lu/%lu",
        (int)request->operation, (int)request->txnType,
        (unsigned long)args.period.fdate, (unsigned long)args.period.ftime,
        (unsigned long)args.period.tdate, (unsigned long)args.period.ttime);

    QueryOperator op   = {0};
    Result_t      init = txnquery()->init(&op);
    if (init.err != ERR_DSC_OK) {
        /* The existing backend's ownership on failed init is unspecified.
         * Never call close() on a failed/uninitialized operator. */
        out.status = REPORT_MGR_QUERY_FAILED;
        out.cause  = init.err;
        LOG_ERROR("reportMgr: query init failed, error=%d", (int)init.err);
        OOP_CALL(printer(), close);
        return out;
    }

    TxnQueryFilter filters;
    configureQuery(request, &args, &filters, &op);
    ErrorDsc_t queryError;
    if (summary || detail) {
        queryError =
            runAggregateReport(&op, &args.period, &recData, &out, summary);
    } else {
        const bool newestOnly =
            (request->operation == REPORT_MGR_REPRINT_LATEST ||
             request->operation == REPORT_MGR_REPRINT_TYPE ||
             request->operation == REPORT_MGR_REPRINT_TRACE ||
             request->operation == REPORT_MGR_REPRINT_REF);
        queryError = runTxnReport(&op, &recData, &out, newestOnly);
    }

    txnquery()->close(&op); /* Exactly once, after successful init(). */

    /* Callback receipt errors take precedence over backend status. */
    if (out.status == REPORT_MGR_RECEIPT_FAILED) {
        return out;
    }
    if (queryError != ERR_DSC_OK) {
        out.status = REPORT_MGR_QUERY_FAILED;
        out.cause  = queryError;
        LOG_ERROR("reportMgr: query/select failed, error=%d", (int)queryError);
    } else if (out.records == 0U) {
        out.status = REPORT_MGR_NO_RECORDS;
        LOG_TRACE("reportMgr: no records matched request");
    } else {
        LOG_TRACE("reportMgr: printed=%lu, records=%llu",
                  (unsigned long)out.receiptsPrinted,
                  (unsigned long long)out.records);
    }
    return out;
}

ReportMgrResult reportMgrReprintLatest(void) {
    const ReportMgrRequest request = {.operation = REPORT_MGR_REPRINT_LATEST,
                                      .txnType   = TXN_ALL};
    return reportMgrRun(&request);
}
