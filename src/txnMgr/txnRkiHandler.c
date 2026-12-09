#include "txnMgr.h"
#include "rki/rki.h"
#include "logger.h"

void prepareRki(void) {

    TxnMgr*        mgr;
    RkiTxnContext* ctx;
    Error_t        ret;

    mgr = txnMgr();

    if (!mgr || !mgr->active || !mgr->stepStarted ||
        mgr->step != TXN_STEP_RKI_PREPARE) {

        return;
    }

    ctx = (RkiTxnContext*)mgr->userData;

    if (mgr->data.core.txnType != TXN_MASTER_KEY_INJECTION || !ctx ||
        ctx->state != RKI_STATE_OTP_HASHED) {

        mgr->fail(TXN_MGR_ERR_RKI_STATE);
        return;
    }

    ret = rkiPrepare(ctx);

    if (ret != ERR_OK) {

        LOG_TXN("RKI: preparation failed rc=%d", (int)ret);

        mgr->fail(TXN_MGR_ERR_RKI_PREPARE);
        return;
    }

    if (ctx->state != RKI_STATE_PREPARED) {

        mgr->fail(TXN_MGR_ERR_RKI_STATE);
        return;
    }

    if (!mgr->next())
        mgr->fail(TXN_MGR_ERR_RKI_STATE);
}