#include "rki.h"
#include "pspCfg.h"

#if PSP_SELECTED == PSP_PNA
#include "psp/pna/rkiPna.h"
#endif

Error_t rkiInit(RkiTxnContext* ctx) {

    if (!ctx)
        return ERR_NULL_PARAMETER;

#if PSP_SELECTED == PSP_PNA
    return rkiPnaInit(ctx);
#else
    return ERR_NOT_SUPPORTED;
#endif
}

Error_t rkiPrepare(RkiTxnContext* ctx) {

    if (!ctx)
        return ERR_NULL_PARAMETER;

#if PSP_SELECTED == PSP_PNA
    return rkiPnaPrepare(ctx);
#else
    return ERR_NOT_SUPPORTED;
#endif
}

void rkiDeinit(RkiTxnContext* ctx) {

    if (!ctx)
        return;

#if PSP_SELECTED == PSP_PNA
    rkiPnaDeinit(ctx);
#endif
}