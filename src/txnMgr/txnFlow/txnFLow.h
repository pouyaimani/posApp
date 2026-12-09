#ifndef TXN_FLOW_H
#define TXN_FLOW_H

#include <stdbool.h>
#include <stdint.h>

#include "state.h"
#include "nth/nth.h"
#include "byteArray.h"
#include "txn.h"

typedef struct TxnFlow TxnFlow;

/* ================= Result ================= */

typedef enum {

    TXN_FLOW_SUCCESS = 0,

    TXN_FLOW_FAILED,

    TXN_FLOW_TIMEOUT

} TxnFlowResult;

/* ================= Stage ================= */

typedef enum {

    TXN_STAGE_IDLE = 0,

    TXN_STAGE_CONNECTING,

    TXN_STAGE_SENDING,

    TXN_STAGE_RECEIVING,

    TXN_STAGE_PARSING

} TxnFlowStage;

/* ================= Status ================= */

typedef struct {

    TxnFlowResult result;

    TxnFlowStage stage;

    /*
     * TXN_FLOW_SUCCESS:
     *     Valid host response code.
     *
     * TXN_FLOW_FAILED / TXN_FLOW_TIMEOUT:
     *     Local error or transport-specific code.
     */
    int code;

} TxnFlowStatus;
/* ================= Callbacks ================= */

typedef int (*TxnBuildFn)(TxnFlow* flow, ByteArray* ba);

typedef int (*TxnParseFn)(TxnFlow* flow, ByteArray* ba);

typedef void (*TxnFlowDone)(TxnFlow* flow, const TxnFlowStatus* status);

typedef void (*TxnFlowStageCb)(TxnFlow* flow);

typedef int (*TxnComposeFn)(TxnFlow* flow);

/*
 * Called after successful composition and building, immediately
 * before sending.
 *
 * Return ERR_OK to allow transmission.
 * Any other result terminates the flow without calling send().
 */
typedef int (*TxnBeforeSendFn)(TxnFlow* flow);

/* ================= Config ================= */

typedef struct {

    TxnType type;

    Mti_t mti;

    PrCode_t prcode;

    uint8_t* feilds;

    uint16_t feildsCnt;

    TxnBuildFn build;

    TxnParseFn parse;

    TxnFlowDone done;

    TxnFlowStageCb onConnecting;

    TxnBeforeSendFn beforeSend;

    TxnFlowStageCb onSending;

    TxnFlowStageCb onReceiving;

    TxnComposeFn compose;

    bool needSettlement;

    bool digitalReceipt;

    bool forcePrint;

} TxnFlowConfig;

/* ================= Runtime ================= */

struct TxnFlow {

    State* owner;

    NthTransaction* tx;

    const TxnFlowConfig* cfg;

    TxnFlowStage stage;

    TxnData* data;

    void* userData;
};

/*
 * Prepare a new transaction before running any steps.
 * Call only on a fresh or fully released flow.
 */
bool txnFlowPrepare(TxnFlow* flow, State* owner, const TxnFlowConfig* cfg);

/*
 * Start communication using an already prepared flow.
 * Preserves transaction data and step runtime.
 */
bool txnFlowConnect(TxnFlow* flow, const char* host, uint16_t port);

void txnFlowInit(TxnFlow* flow);

int8_t txnStart(TxnFlowConfig* cfg, TxnFlow* flow, State* owner);

bool txnRun(TxnFlow* flow, State* owner, const char* host, uint16_t port,
            const TxnFlowConfig* cfg);

void txnFlowRelease(TxnFlow* flow);

#endif