#ifndef RKI_SESSION_H_
#define RKI_SESSION_H_

#include "txnMgr.h"

typedef enum {
    RKI_SESSION_ERR_NONE = 0,
    RKI_SESSION_ERR_RUN_REJECTED,
    RKI_SESSION_ERR_TRANSACTION,
    RKI_SESSION_ERR_INVALID_STATE
} RkiSessionError;

typedef struct {
    RkiSessionError error;

    TxnType    txnType;
    TxnMgrStep step;

    int code;

} RkiSessionReport;

typedef void (*RkiSessionDone)(const RkiSessionReport* report);

/*
 * Returns true if the session is accepted.
 * Returns false if the session cannot start.
 */
bool rkiSessionStart(RkiSessionDone done);

/*
 * Call from the serialized application loop,
 * outside transaction/provider callbacks.
 */
void rkiSessionProcess(void);

bool rkiSessionIsActive(void);

#endif