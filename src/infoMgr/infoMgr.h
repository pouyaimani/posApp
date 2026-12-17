#ifndef INFO_MGR_H_
#define INFO_MGR_H_

#include "state.h"
#include "ui/infoPage.h"
#include "txn.h"

typedef enum { INFO_RES_FINISH, INFO_RES_CANCEL, INFO_RES_TIMEOUT } InfoResult;

typedef enum {
    INFO_MODE_NORMAL,
    INFO_MODE_DEV_INFO,
    INFO_MODE_DIGITAL_REC,
    INFO_MODE_SHIFT
} InfoMode;

typedef void (*InfoDone)(InfoResult res, void* arg);

typedef struct {
    State*   onFinish;
    State*   onCancel;
    InfoDone done;
    void*    userData;
} InfoFinishCtx;

typedef struct {
    int             shiftIdx;
    char*           startDate;
    char*           endDate;
    lv_text_align_t startDateAlign;
    lv_text_align_t endDateAlign;
} ShiftInfoCtx_t;

typedef struct {
    State* state;
    void (*run)(InfoType_t type, InfoFinishCtx* ctx, const char* title,
                const char* body);
    void (*runDevInfo)(InfoFinishCtx* ctx);
    void (*runDigitalReceipt)(InfoFinishCtx* ctx, TxnData* txnData);
    void (*runShift)(InfoFinishCtx* ctx, ShiftInfoCtx_t shiftCtx);
    InfoFinishCtx finishCtx;
    InfoMode      mode;
    uint32_t      timeout;
} InfoMgr;

InfoMgr* infoMgr();

extern InfoFinishCtx infoFinishCtx;

void infoDoneCommon(InfoResult result, void* userData);

void infoMgrsetCommon();

#endif