#ifndef RKI_H_
#define RKI_H_

#include "error.h"
#include "rkiTxnCtx.h"

Error_t rkiInit(RkiTxnContext* ctx);

Error_t rkiPrepare(RkiTxnContext* ctx);

void rkiDeinit(RkiTxnContext* ctx);

#endif