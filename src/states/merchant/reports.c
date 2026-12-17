/*
 * Replacement for the old Reports state implementation.
 * Only menu navigation, input, localization and display live here.
 * Query, aggregation, receipt construction and printing live in reportMgr.c.
 */
#include "merchant.h"
#include "states/states.h"

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>

#include "logger.h"
#include "display.h"
#include "ui/menu.h"
#include "utility/utility.h"
#include "phrases/phrases.h"
#include "ui/infoPage.h"
#include "inputMgr/inputMgr.h"
#include "menuMgr/menuMgr.h"
#include "infoMgr/infoMgr.h"
#include "reportMgr/reportMgr.h"

typedef enum {
    REP_ITEM_REPRINT = 0,
    REP_ITEM_DAILY,
    REP_ITEM_SUMMARY,
    REP_ITEM_DETAILS,
    REP_ITEM_ALL
} ReportsItem_t;

typedef enum {
    REPRINT_ALL = 0,
    REPRINT_PURCHASE,
    REPRINT_BILL,
    REPRINT_VOUCHER,
    REPRINT_TOPUP,
    REPRINT_TRACE,
    REPRINT_REF,
    REPRINT_END
} PrintItem_t;

static const Phrases_t reportsItemTxt[REP_ITEM_ALL] = {
    PHRASE_REPRINT, PHRASE_DAILY_REPORT, PHRASE_SUMMARY_REPORT,
    PHRASE_TRANACTION_DETAILS};

/* The indices MUST match PrintItem_t. The legacy code swapped two labels. */
static const Phrases_t printItemTxt[REPRINT_END] = {
    PHRASE_TXN_ALL,         PHRASE_TXN_PURCHASE, PHRASE_TXN_BILL,
    PHRASE_TXN_VOUCHER,     PHRASE_TXN_TOPUP,    PHRASE_BASED_ON_TRACE,
    PHRASE_BASED_ON_REF_NUM};

static ReportsItem_t    selectedReport;
static ReportMgrRequest request;
static TxnQueryDsc      inputValues; /* Buffers for keypad text only. */

/* These allocations preserve the ownership scheme in the original menu code.
 * Confirm whether menuMgr takes responsibility for freeing them. */
static Menu* reportsMenu;
static Menu* printMenu;

static void extractData();
static void getStartDate();
static void getStartTime();
static void getEndDate();
static void getEndTime();

static void resetRequest(ReportMgrOperation operation) {
    memset(&request, 0, sizeof(request));
    memset(&inputValues, 0, sizeof(inputValues));
    request.operation = operation;
    request.txnType   = TXN_ALL;
}

void infoErrDone(InfoResult result, void* userData) {
    CallBackNoArg_t cb = userData;
    cb();
}

static void showInputError(CallBackNoArg_t* retry, bool isDate) {
    infoMgr()->run(
        INFO_ERROR, &(InfoFinishCtx){.done = infoErrDone, .userData = retry},
        phraseGetDef(isDate ? PHRASE_INVALID_DATE : PHRASE_INVALID_TIME), "");
}

void showReportResultError(const ReportMgrResult* result,
                           CallBackNoArg_t*       prev) {
    Phrases_t   phrase;
    const char* detail = "";
    switch (result->status) {
    case REPORT_MGR_NO_RECORDS:
        phrase = PHRASE_TXN_NOT_FND;
        break;
    case REPORT_MGR_INVALID_PERIOD:
        phrase = PHRASE_INVALID_DATE_TIME;
        break;
    case REPORT_MGR_PRINTER_NOT_READY:
        phrase = PHRASE_NO_RESULT;
        /* Replace with your project's localized printer-error phrase. */
        detail = "Printer not ready";
        break;
    default:
        phrase = PHRASE_NO_RESULT;
        break;
    }
    LOG_ERROR("reportsUI: status=%d, backend=%d, printer=%d, records=%llu",
              (int)result->status, (int)result->cause,
              (int)result->printerStatus, (unsigned long long)result->records);
    infoMgr()->run(INFO_ERROR,
                   &(InfoFinishCtx){.done = infoErrDone, .userData = prev},
                   phraseGetDef(phrase), detail);
}

/** Bounded unsigned decimal parser; rejects overflow and unterminated data. */
static bool parseU64(const char* text, size_t capacity, uint64_t* out) {
    uint64_t value      = 0;
    bool     foundDigit = false;
    if (text == NULL || out == NULL || capacity == 0U) {
        return false;
    }
    for (size_t i = 0; i < capacity; ++i) {
        const unsigned char digit = (unsigned char)text[i];
        if (digit == '\0') {
            if (foundDigit) {
                *out = value;
            }
            return foundDigit;
        }
        if (digit < '0' || digit > '9') {
            return false;
        }
        const unsigned int n = (unsigned int)(digit - '0');
        if (value > (UINT64_MAX - n) / 10U) {
            return false;
        }
        value      = value * 10U + n;
        foundDigit = true;
    }
    return false;
}

static ReportMgrStatus prepareRequest(void) {
    uint64_t value;
    switch (request.operation) {
    case REPORT_MGR_REPRINT_TRACE:
        if (!parseU64(inputValues.trace, sizeof(inputValues.trace), &value) ||
            value > UINT32_MAX) {
            return REPORT_MGR_INVALID_ARGUMENT;
        }
        request.trace = (uint32_t)value;
        break;
    case REPORT_MGR_REPRINT_REF:
        if (!parseU64(inputValues.refNum, sizeof(inputValues.refNum), &value)) {
            return REPORT_MGR_INVALID_ARGUMENT;
        }
        request.refNum = value;
        break;
    case REPORT_MGR_SUMMARY:
    case REPORT_MGR_DETAILED:
        if (jalaliDateStrToGregorianUint(inputValues.startDate,
                                         &request.period.fdate) != 0 ||
            jalaliDateStrToGregorianUint(inputValues.endDate,
                                         &request.period.tdate) != 0 ||
            timeStrToUint(inputValues.startTime, &request.period.ftime) != 0 ||
            timeStrToUint(inputValues.endTime, &request.period.ttime) != 0) {
            return REPORT_MGR_INVALID_ARGUMENT;
        }
        break;
    default:
        break;
    }
    return REPORT_MGR_OK;
}

/* ------------------------------ Reprint UI ------------------------------ */

void onTraceRefInDone(InputResult result, void* userData) {
    if (result == INPUT_RES_FINISHED) {
        if (jalaliDateStrToGregorianUint(inputValues.startDate,
                                         &request.period.fdate) != 0) {
            showInputError(getStartDate, true);
        } else {
            extractData();
        }
    } else {
        onReports();
    }
}

static void setReprintItem(int idx, void* userData) {
    (void)userData;
    if (idx < 0 || idx >= (int)REPRINT_END) {
        LOG_ERROR("reportsUI: invalid print item %d", idx);
        return;
    }

    const PrintItem_t item = (PrintItem_t)idx;
    LOG_TRACE("reportsUI: report=%d, option=%d", (int)selectedReport, idx);

    if (selectedReport == REP_ITEM_DETAILS) {
        request.operation = REPORT_MGR_DETAILED;
        switch (item) {
        case REPRINT_ALL:
            request.txnType = TXN_ALL;
            break;
        case REPRINT_PURCHASE:
            request.txnType = TXN_PURCHASE;
            break;
        case REPRINT_BILL:
            request.txnType = TXN_BILL;
            break;
        case REPRINT_VOUCHER:
            request.txnType = TXN_VOUCHER;
            break;
        case REPRINT_TOPUP:
            request.txnType = TXN_TOPUP;
            break;
        default:
            return; /* Trace/ref options not displayed in detail menu. */
        }
        getStartDate();
        return;
    }

    switch (item) {
    case REPRINT_ALL:
        request.operation = REPORT_MGR_REPRINT_LATEST;
        break;
    case REPRINT_PURCHASE:
    case REPRINT_BILL:
    case REPRINT_VOUCHER:
    case REPRINT_TOPUP:
        request.operation = REPORT_MGR_REPRINT_TYPE;
        switch (item) {
        case REPRINT_PURCHASE:
            request.txnType = TXN_PURCHASE;
            break;
        case REPRINT_BILL:
            request.txnType = TXN_BILL;
            break;
        case REPRINT_VOUCHER:
            request.txnType = TXN_VOUCHER;
            break;
        case REPRINT_TOPUP:
            request.txnType = TXN_TOPUP;
            break;
        default:
            break;
        }
        break;
    case REPRINT_TRACE:
        request.operation = REPORT_MGR_REPRINT_TRACE;
        inmgr()->run(
            &(InputCfg){.type           = INPUT_TYPE_KEYPAD,
                        .mode           = INMD_ENTER_NUMBERS,
                        .title          = phraseGetDef(PHRASE_ENTER_TRACE),
                        .info           = "",
                        .maxLen         = LEN_MAX_TRACE_IN,
                        .timeout        = BACK_IDLE_TMO,
                        .tocb           = back2idle,
                        .statusBarTitle = phraseGetDef(PHRASE_ENTER_TRACE)},
            onTraceRefInDone, NULL);
        inmgr()->commit(inputValues.trace, NULL, sizeof(inputValues.trace));
        return;
    case REPRINT_REF:
        request.operation = REPORT_MGR_REPRINT_REF;
        inmgr()->run(
            &(InputCfg){.type           = INPUT_TYPE_KEYPAD,
                        .mode           = INMD_ENTER_NUMBERS,
                        .title          = phraseGetDef(PHRASE_ENTER_REF_NUM),
                        .info           = "",
                        .maxLen         = LEN_MAX_REF_NUM_IN,
                        .timeout        = BACK_IDLE_TMO,
                        .tocb           = back2idle,
                        .statusBarTitle = phraseGetDef(PHRASE_ENTER_REF_NUM)},
            onTraceRefInDone, NULL);
        inmgr()->commit(inputValues.refNum, NULL, sizeof(inputValues.refNum));
        return;
    default:
        return;
    }
    extractData();
}

static bool startPrintMenu(uint8_t count) {
    printMenu = (Menu*)MEM_ALLOC(sizeof(*printMenu));
    if (printMenu == NULL) {
        LOG_ERROR("reportsUI: can't allocate print menu");
        return false;
    }
    ui_menu_create(printMenu, disp()->screen,
                   phraseGetDef(PHRASE_MENU_REPORTS));
    for (uint8_t i = 0; i < count; ++i) {
        ui_menu_addItem(printMenu, phraseGetDef(printItemTxt[i]),
                        LV_TEXT_ALIGN_RIGHT, NULL, setReprintItem, NULL);
    }
    menuMgr()->run(printMenu, NULL,
                   &(MenuMgrCfg){
                       .timeout   = BACK_IDLE_TMO,
                       .onTimeOut = back2idle,
                       .onExit    = onReports,
                       .userData  = NULL,
                       .ownsMenu  = true,
                   });
    return true;
}

static void rePrint() {
    resetRequest(REPORT_MGR_REPRINT_LATEST);
    if (!startPrintMenu(REPRINT_END)) {
        onReports();
    }
}

static void dailyReport() {
    resetRequest(REPORT_MGR_DAILY);
    extractData();
}

static void summaryReport() {
    resetRequest(REPORT_MGR_SUMMARY);
    getStartDate();
}

static void detailsReport() {
    resetRequest(REPORT_MGR_DETAILED);
    if (!startPrintMenu(REPRINT_TRACE)) {
        onReports();
    }
}

/* ---------------------- Jalali date/time input UI ----------------------- */

void onStartDateDone(InputResult result, void* userData) {
    if (result == INPUT_RES_FINISHED) {
        if (jalaliDateStrToGregorianUint(inputValues.startDate,
                                         &request.period.fdate) != 0) {
            showInputError(getStartDate, true);
        } else {
            getStartTime();
        }
    } else {
        onReports();
    }
}

static void getStartDate() {
    uint32_t date, time;
    getDateTimeUint(&date, &time);
    DEFINE_STRING(datestr, 32);
    dateToRawStr(date, datestr, sizeof(datestr));

    inmgr()->run(&(InputCfg){.type           = INPUT_TYPE_KEYPAD,
                             .mode           = INMD_ENTER_DATE,
                             .title          = phraseGetDef(PHRASE_FROM_DATE),
                             .info           = "",
                             .maxLen         = LEN_MAX_DATE_IN,
                             .timeout        = BACK_IDLE_TMO,
                             .tocb           = back2idle,
                             .statusBarTitle = phraseGetDef(PHRASE_FROM_DATE)},
                 onStartDateDone, NULL);
    inmgr()->set(INPUT_TYPE_KEYPAD, datestr);
    inmgr()->commit(inputValues.startDate, NULL, sizeof(inputValues.startDate));
}

static void validateStartTime(void* userData) {
    (void)userData;
    if (timeStrToUint(inputValues.startTime, &request.period.ftime) != 0) {
        showInputError(getStartTime, false);
    }
}

void onStartTimeDone(InputResult result, void* userData) {
    if (result == INPUT_RES_FINISHED) {
        if (timeStrToUint(inputValues.startTime, &request.period.ftime) != 0) {
            showInputError(getStartTime, false);
        } else {
            getEndDate();
        }
    } else {
        onReports();
    }
}

static void getStartTime() {
    // runReportInput(INMD_ENTER_TIME, phraseGetDef(PHRASE_FROM_TIME),
    //                inputValues.startTime, sizeof(inputValues.startTime),
    //                LEN_MAX_TIME_IN, getEndDate, validateStartTime, NULL,
    //                "000000");

    inmgr()->run(&(InputCfg){.type           = INPUT_TYPE_KEYPAD,
                             .mode           = INMD_ENTER_TIME,
                             .title          = phraseGetDef(PHRASE_FROM_TIME),
                             .info           = "",
                             .maxLen         = LEN_MAX_TIME_IN,
                             .timeout        = BACK_IDLE_TMO,
                             .tocb           = back2idle,
                             .statusBarTitle = phraseGetDef(PHRASE_FROM_TIME)},
                 onStartTimeDone, NULL);
    inmgr()->set(INPUT_TYPE_KEYPAD, "000000");
    inmgr()->commit(inputValues.startTime, NULL, sizeof(inputValues.startTime));
}

// static void validateEndDate(void* userData) {
//     (void)userData;
//     if (jalaliDateStrToGregorianUint(inputValues.endDate,
//                                      &request.period.tdate) != 0) {
//         showInputError(getEndDate, true);
//     }
// }

void onEndDateDone(InputResult result, void* userData) {
    if (result == INPUT_RES_FINISHED) {
        if (jalaliDateStrToGregorianUint(inputValues.endDate,
                                         &request.period.tdate) != 0) {
            showInputError(getEndDate, true);
        } else {
            getEndTime();
        }
    } else {
        onReports();
    }
}

static void getEndDate() {
    uint32_t date, time;
    getDateTimeUint(&date, &time);
    DEFINE_STRING(datestr, 32);
    dateToRawStr(date, datestr, sizeof(datestr));
    // runReportInput(INMD_ENTER_DATE, phraseGetDef(PHRASE_TO_DATE),
    //                inputValues.endDate, sizeof(inputValues.endDate),
    //                LEN_MAX_DATE_IN, getEndTime, validateEndDate, NULL,
    //                datestr);

    inmgr()->run(&(InputCfg){.type           = INPUT_TYPE_KEYPAD,
                             .mode           = INMD_ENTER_DATE,
                             .title          = phraseGetDef(PHRASE_TO_DATE),
                             .info           = "",
                             .maxLen         = LEN_MAX_DATE_IN,
                             .timeout        = BACK_IDLE_TMO,
                             .tocb           = back2idle,
                             .statusBarTitle = phraseGetDef(PHRASE_TO_DATE)},
                 onEndDateDone, NULL);
    inmgr()->set(INPUT_TYPE_KEYPAD, datestr);
    inmgr()->commit(inputValues.endDate, NULL, sizeof(inputValues.endDate));
}

static void validateEndTime(void* userData) {
    (void)userData;
    if (timeStrToUint(inputValues.endTime, &request.period.ttime) != 0) {
        showInputError(getEndTime, false);
    }
}

void onEndTimeDone(InputResult result, void* userData) {
    if (result == INPUT_RES_FINISHED) {
        if (timeStrToUint(inputValues.endTime, &request.period.ttime) != 0) {
            showInputError(getEndTime, false);
        } else {
            extractData();
        }
    } else {
        onReports();
    }
}

static void getEndTime() {
    uint32_t date, time;
    getDateTimeUint(&date, &time);
    DEFINE_STRING(timestr, 32);
    timeToRawStr(time, timestr, sizeof(timestr));
    // runReportInput(INMD_ENTER_TIME, phraseGetDef(PHRASE_TO_TIME),
    //                inputValues.endTime, sizeof(inputValues.endTime),
    //                LEN_MAX_TIME_IN, extractData, validateEndTime, NULL,
    //                timestr);

    inmgr()->run(&(InputCfg){.type           = INPUT_TYPE_KEYPAD,
                             .mode           = INMD_ENTER_TIME,
                             .title          = phraseGetDef(PHRASE_TO_TIME),
                             .info           = "",
                             .maxLen         = LEN_MAX_TIME_IN,
                             .timeout        = BACK_IDLE_TMO,
                             .tocb           = back2idle,
                             .statusBarTitle = phraseGetDef(PHRASE_TO_TIME)},
                 onEndTimeDone, NULL);
    inmgr()->set(INPUT_TYPE_KEYPAD, timestr);
    inmgr()->commit(inputValues.endTime, NULL, sizeof(inputValues.endTime));
}

/* ----------------------------- Execute UI ------------------------------- */

static void extractData() {
    const ReportMgrStatus validation = prepareRequest();
    if (validation != REPORT_MGR_OK) {
        const ReportMgrResult error = {.status = validation};
        showReportResultError(&error, onReports);
        return;
    }

    SHOW_INFO(INFO_WAITING, phraseGetDef(PHRASE_EXTRACTING_DATA),
              phraseGetDef(PHRASE_PLEASE_WAIT));
    infoPage()->forceUpdate();

    const ReportMgrResult result = reportMgrRun(&request);
    infoPage()->hide();

    if (result.status != REPORT_MGR_OK) {
        showReportResultError(&result, onReports);
        return;
    }
    onReports();
}

/* ----------------------------- Root Reports ----------------------------- */
static void setReportItem(int idx, void* userData) {
    (void)userData;
    if (idx >= 0 && idx < (int)REP_ITEM_ALL) {
        selectedReport = (ReportsItem_t)idx;
    }
    switch (idx) {
    case REP_ITEM_REPRINT:
        rePrint();
        break;
    case REP_ITEM_DAILY:
        dailyReport();
        break;
    case REP_ITEM_SUMMARY:
        summaryReport();
        break;
    case REP_ITEM_DETAILS:
        detailsReport();
        break;

    default:
        break;
    }
}

void onReports() {
    reportsMenu = (Menu*)MEM_ALLOC(sizeof(*reportsMenu));
    if (reportsMenu == NULL) {
        LOG_ERROR("reportsUI: can't allocate reports menu");
        return;
    }
    ui_menu_create(reportsMenu, disp()->screen,
                   phraseGetDef(PHRASE_MENU_REPORTS));
    for (uint8_t i = 0; i < REP_ITEM_ALL; ++i) {
        ui_menu_addItem(reportsMenu, phraseGetDef(reportsItemTxt[i]),
                        LV_TEXT_ALIGN_RIGHT, NULL, setReportItem,
                        (void*)(uintptr_t)i);
    }
    menuMgr()->run(reportsMenu, NULL,
                   &(MenuMgrCfg){
                       .timeout   = BACK_IDLE_TMO,
                       .onTimeOut = back2idle,
                       .onExit    = onMerchant,
                       .userData  = NULL,
                       .ownsMenu  = true,
                   });
}
