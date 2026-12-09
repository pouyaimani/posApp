#ifndef RKI_PNA_H_
#define RKI_PNA_H_

#include "../../rkiTxnCtx.h"
#include "error.h"

Error_t rkiPnaInit(RkiTxnContext* ctx);

Error_t rkiPnaPrepare(RkiTxnContext* ctx);

Error_t rkiPnaPrepareEcc(RkiTxnContext* ctx);

void rkiPnaDeinit(RkiTxnContext* ctx);

#endif