#ifndef REPORT_MGR_H
#define REPORT_MGR_H

#include <stdint.h>
#include "txn.h"             /* TxnType / TXN_ALL. */
#include "record/txnQuery.h" /* QueryDateTimeFilter / ErrorDsc_t. */
#include "printer/printer.h" /* PrinterStatus_t. */

#ifdef __cplusplus
extern "C" {
#endif

/**
 * All operations are synchronous. Call from a task that may perform DB and
 * printer I/O; do not call directly from an interrupt or an LVGL event.
 */
typedef enum {
    REPORT_MGR_REPRINT_LATEST = 0, /* One newest transaction, any type. */
    REPORT_MGR_REPRINT_TYPE,       /* One newest transaction of txnType. */
    REPORT_MGR_REPRINT_TRACE,      /* Latest receipt matching trace. */
    REPORT_MGR_REPRINT_REF,        /* Latest receipt matching reference. */
    REPORT_MGR_DAILY,              /* Today, all transaction types. */
    REPORT_MGR_SUMMARY,            /* Aggregated report for a date interval. */
    REPORT_MGR_DETAILED            /* Itemized report for a date interval. */
} ReportMgrOperation;

typedef struct {
    ReportMgrOperation  operation;
    TxnType             txnType; /* Used by REPRINT_TYPE and DETAILED. */
    uint32_t            trace;   /* Used by REPRINT_TRACE. */
    uint64_t            refNum;  /* Used by REPRINT_REF. */
    QueryDateTimeFilter period;  /* Used by SUMMARY and DETAILED. */
} ReportMgrRequest;

typedef enum {
    REPORT_MGR_OK = 0,
    REPORT_MGR_INVALID_ARGUMENT,
    REPORT_MGR_INVALID_PERIOD,
    REPORT_MGR_PRINTER_NOT_READY,
    REPORT_MGR_QUERY_FAILED,
    REPORT_MGR_NO_RECORDS,
    REPORT_MGR_RECEIPT_FAILED
} ReportMgrStatus;

typedef struct {
    ReportMgrStatus status;
    ErrorDsc_t      cause;         /* Backend error if one was supplied. */
    PrinterStatus_t printerStatus; /* Meaningful when printer isn't ready. */
    uint64_t        records; /* Transactions handled (sum counts in summary). */
    uint32_t receiptsPrinted; /* A detail/summary report = one document. */
} ReportMgrResult;

/** Execute a new, independent request. No GUI or state-machine dependency. */
ReportMgrResult reportMgrRun(const ReportMgrRequest* request);

/** One-call convenience API: newest transaction, regardless of its type. */
ReportMgrResult reportMgrReprintLatest(void);

#ifdef __cplusplus
}
#endif

#endif /* REPORT_MGR_H */
