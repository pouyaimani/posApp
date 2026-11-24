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

static State*    mainMenu;
static SubState* subReports[REP_ITEM_ALL];
static SubState* extractData;
static SubState* getStartDate;
static SubState* getStartTime;
static SubState* getEndDate;
static SubState* getEndTime;

static ReportsItem_t    selectedReport;
static ReportMgrRequest request;
static TxnQueryDsc      inputValues; /* Buffers for keypad text only. */

/* These allocations preserve the ownership scheme in the original menu code.
 * Confirm whether menuMgr takes responsibility for freeing them. */
static Menu* reportsMenu;
static Menu* printMenu;

static void resetRequest(ReportMgrOperation operation) {
    memset(&request, 0, sizeof(request));
    memset(&inputValues, 0, sizeof(inputValues));
    request.operation = operation;
    request.txnType   = TXN_ALL;
}

static SubState* newSubState(State* parent, const char* name) {
    SubState* sub = (SubState*)MEM_ALLOC(sizeof(*sub));
    if (sub != NULL) {
        OOP_CALL_CTOR(State, sub, parent, name);
    } else {
        LOG_ERROR("reportsUI: can't allocate substate %s", name);
    }
    return sub;
}

static void showInputError(SubState* retry, bool isDate) {
    infoMgrsetCommon(retry, retry);
    infoMgr()->run(
        INFO_ERROR, &infoFinishCtx,
        phraseGetDef(isDate ? PHRASE_INVALID_DATE : PHRASE_INVALID_TIME), "");
}

void showReportResultError(const ReportMgrResult* result, State* prev) {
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
    infoMgrsetCommon(prev, prev);
    infoMgr()->run(INFO_ERROR, &infoFinishCtx, phraseGetDef(phrase), detail);
}

static void runReportInput(InputMode mode, const char* title, char* output,
                           size_t outputSize, uint16_t max, SubState* next,
                           CallBack_t cb, void* userData, const char* def) {
    memset(&inFinishCtx, 0, sizeof(inFinishCtx));
    inFinishCtx.onFinish = next;
    inFinishCtx.onCancel = mainMenu;
    inFinishCtx.cb       = cb;
    inFinishCtx.userData = userData;

    inmgr()->run(&(InputCfg){.type           = INPUT_TYPE_KEYPAD,
                             .mode           = mode,
                             .title          = title,
                             .info           = "",
                             .maxLen         = max,
                             .timeout        = BACK_IDLE_TMO,
                             .tocb           = back2idle,
                             .statusBarTitle = title},
                 inputCompleteCbOnFinish, &inFinishCtx);
    inmgr()->set(INPUT_TYPE_KEYPAD, def);
    inmgr()->commit(output, NULL, outputSize);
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
        SM_GOTO(getStartDate);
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
        runReportInput(INMD_ENTER_NUMBERS, phraseGetDef(PHRASE_ENTER_TRACE),
                       inputValues.trace, sizeof(inputValues.trace),
                       LEN_MAX_TRACE_IN, extractData, NULL, NULL, "");
        return;
    case REPRINT_REF:
        request.operation = REPORT_MGR_REPRINT_REF;
        runReportInput(INMD_ENTER_NUMBERS, phraseGetDef(PHRASE_ENTER_REF_NUM),
                       inputValues.refNum, sizeof(inputValues.refNum),
                       LEN_MAX_REF_NUM_IN, extractData, NULL, NULL, "");
        return;
    default:
        return;
    }
    SM_GOTO(extractData);
}

static bool startPrintMenu(State* parent, uint8_t count) {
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
    menuMgr()->run(printMenu, parent, &menuCfgBack2idleOBM);
    return true;
}

STATE_DEF_ENTER(RePrint) {
    resetRequest(REPORT_MGR_REPRINT_LATEST);
    if (!startPrintMenu(state->parent, REPRINT_END)) {
        SM_GOTO(mainMenu);
    }
}

static void RePrint(State* parent) {
    SubState* sub                = newSubState(parent, "reprint");
    subReports[REP_ITEM_REPRINT] = sub;
    if (sub != NULL) {
        sub->vtable.enter = STATE_ENTER(RePrint);
    }
}

/* ------------------------------- Reports UI ----------------------------- */

STATE_DEF_ENTER(DailyReport) {
    resetRequest(REPORT_MGR_DAILY);
    SM_GOTO(extractData);
}

static void DailyReport(State* parent) {
    SubState* sub              = newSubState(parent, "daily report");
    subReports[REP_ITEM_DAILY] = sub;
    if (sub != NULL) {
        sub->vtable.enter = STATE_ENTER(DailyReport);
    }
}

STATE_DEF_ENTER(SummaryReport) {
    resetRequest(REPORT_MGR_SUMMARY);
    SM_GOTO(getStartDate);
}

static void SummaryReport(State* parent) {
    SubState* sub                = newSubState(parent, "summary report");
    subReports[REP_ITEM_SUMMARY] = sub;
    if (sub != NULL) {
        sub->vtable.enter = STATE_ENTER(SummaryReport);
    }
}

STATE_DEF_ENTER(DetailsReport) {
    resetRequest(REPORT_MGR_DETAILED);
    if (!startPrintMenu(state->parent, REPRINT_TRACE)) {
        SM_GOTO(mainMenu);
    }
}

static void DetailsReport(State* parent) {
    SubState* sub                = newSubState(parent, "detailed report");
    subReports[REP_ITEM_DETAILS] = sub;
    if (sub != NULL) {
        sub->vtable.enter = STATE_ENTER(DetailsReport);
    }
}

/* ---------------------- Jalali date/time input UI ----------------------- */

static void validateStartDate(void* userData) {
    (void)userData;
    if (jalaliDateStrToGregorianUint(inputValues.startDate,
                                     &request.period.fdate) != 0) {
        showInputError(getStartDate, true);
    }
}

STATE_DEF_ENTER(GetStartDate) {
    uint32_t date, time;
    getDateTimeUint(&date, &time);
    DEFINE_STRING(datestr, 32);
    dateToRawStr(date, datestr, sizeof(datestr));
    runReportInput(INMD_ENTER_DATE, phraseGetDef(PHRASE_FROM_DATE),
                   inputValues.startDate, sizeof(inputValues.startDate),
                   LEN_MAX_DATE_IN, getStartTime, validateStartDate, NULL,
                   datestr);
}

static void validateStartTime(void* userData) {
    (void)userData;
    if (timeStrToUint(inputValues.startTime, &request.period.ftime) != 0) {
        showInputError(getStartTime, false);
    }
}

STATE_DEF_ENTER(GetStartTime) {
    runReportInput(INMD_ENTER_TIME, phraseGetDef(PHRASE_FROM_TIME),
                   inputValues.startTime, sizeof(inputValues.startTime),
                   LEN_MAX_TIME_IN, getEndDate, validateStartTime, NULL,
                   "000000");
}

static void validateEndDate(void* userData) {
    (void)userData;
    if (jalaliDateStrToGregorianUint(inputValues.endDate,
                                     &request.period.tdate) != 0) {
        showInputError(getEndDate, true);
    }
}

STATE_DEF_ENTER(GetEndDate) {
    uint32_t date, time;
    getDateTimeUint(&date, &time);
    DEFINE_STRING(datestr, 32);
    dateToRawStr(date, datestr, sizeof(datestr));
    runReportInput(INMD_ENTER_DATE, phraseGetDef(PHRASE_TO_DATE),
                   inputValues.endDate, sizeof(inputValues.endDate),
                   LEN_MAX_DATE_IN, getEndTime, validateEndDate, NULL, datestr);
}

static void validateEndTime(void* userData) {
    (void)userData;
    if (timeStrToUint(inputValues.endTime, &request.period.ttime) != 0) {
        showInputError(getEndTime, false);
    }
}

STATE_DEF_ENTER(GetEndTime) {
    uint32_t date, time;
    getDateTimeUint(&date, &time);
    DEFINE_STRING(timestr, 32);
    timeToRawStr(time, timestr, sizeof(timestr));
    runReportInput(INMD_ENTER_TIME, phraseGetDef(PHRASE_TO_TIME),
                   inputValues.endTime, sizeof(inputValues.endTime),
                   LEN_MAX_TIME_IN, extractData, validateEndTime, NULL,
                   timestr);
}

/* ----------------------------- Execute UI ------------------------------- */

STATE_DEF_ENTER(ExtractData) {
    const ReportMgrStatus validation = prepareRequest();
    if (validation != REPORT_MGR_OK) {
        const ReportMgrResult error = {.status = validation};
        showReportResultError(&error, mainMenu);
        return;
    }

    SHOW_INFO(INFO_WAITING, phraseGetDef(PHRASE_EXTRACTING_DATA),
              phraseGetDef(PHRASE_PLEASE_WAIT));
    infoPage()->forceUpdate();

    const ReportMgrResult result = reportMgrRun(&request);
    infoPage()->hide();

    if (result.status != REPORT_MGR_OK) {
        showReportResultError(&result, mainMenu);
        return;
    }
    SM_GOTO(mainMenu);
}

static void ExtractData(State* parent) {
    extractData = newSubState(parent, "extract data");
    if (extractData != NULL) {
        extractData->vtable.enter = STATE_ENTER(ExtractData);
    }
}

/* ----------------------------- Root Reports ----------------------------- */

static void setReportItem(int idx, void* userData) {
    (void)userData;
    if (idx >= 0 && idx < (int)REP_ITEM_ALL) {
        selectedReport = (ReportsItem_t)idx;
    }
}

STATE_DEF_ENTER(Reports) {
    reportsMenu = (Menu*)MEM_ALLOC(sizeof(*reportsMenu));
    if (reportsMenu == NULL) {
        LOG_ERROR("reportsUI: can't allocate reports menu");
        return;
    }
    ui_menu_create(reportsMenu, disp()->screen,
                   phraseGetDef(PHRASE_MENU_REPORTS));
    for (uint8_t i = 0; i < REP_ITEM_ALL; ++i) {
        if (subReports[i] != NULL) {
            ui_menu_addItem(reportsMenu, phraseGetDef(reportsItemTxt[i]),
                            LV_TEXT_ALIGN_RIGHT, subReports[i], setReportItem,
                            (void*)(uintptr_t)i);
        }
    }
    menuMgr()->run(reportsMenu, state->parent, &menuCfgBack2idleOBM);
}

OOP_CTOR(Reports, State* parent, const char* name) {
    OOP_CALL_CTOR(State, self, parent, name);
    mainMenu                = self;
    self->base.vtable.enter = STATE_ENTER(Reports);

    RePrint(self);
    DailyReport(self);
    SummaryReport(self);
    DetailsReport(self);
    ExtractData(self);

    /* Make date/time inputs children of Reports, just like extractData. */
    getStartDate = newSubState(self, "get start date");
    getStartTime = newSubState(self, "get start time");
    getEndDate   = newSubState(self, "get end date");
    getEndTime   = newSubState(self, "get end time");
    if (getStartDate != NULL)
        getStartDate->vtable.enter = STATE_ENTER(GetStartDate);
    if (getStartTime != NULL)
        getStartTime->vtable.enter = STATE_ENTER(GetStartTime);
    if (getEndDate != NULL)
        getEndDate->vtable.enter = STATE_ENTER(GetEndDate);
    if (getEndTime != NULL)
        getEndTime->vtable.enter = STATE_ENTER(GetEndTime);
}
