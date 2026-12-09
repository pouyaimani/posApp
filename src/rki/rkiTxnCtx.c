#include "rkiTxnCtx.h"
#include "logger.h"
#include "error.h"

#include <string.h>
Error_t rkiTxnAcceptOtp(RkiTxnContext* ctx, const char* otp, size_t otpLen,
                        RkiSha1Fn sha1) {

    size_t            i;
    Error_t           ret;
    volatile uint8_t* p;

    if (!ctx || !otp || !sha1) {

        LOG_TXN("RKI[OTP] invalid arguments");

        return ERR_NULL_PARAMETER;
    }

    if (ctx->state != RKI_STATE_STARTED) {

        LOG_TXN("RKI[OTP] invalid state=%d", (int)ctx->state);

        return ERR_NOK;
    }

    if (otpLen < RKI_OTP_MIN_LEN || otpLen > RKI_OTP_MAX_LEN) {

        LOG_TXN("RKI[OTP] invalid length");

        return ERR_BAD_PARAMETER;
    }

    /*
     * Validate digits without converting the OTP
     * into an integer. Leading zeros are significant.
     */
    for (i = 0u; i < otpLen; ++i) {

        if (otp[i] < '0' || otp[i] > '9') {

            LOG_TXN("RKI[OTP] invalid character");

            return ERR_BAD_PARAMETER;
        }
    }

    memset(ctx->otpHash, 0, sizeof(ctx->otpHash));

    /*
     * Generate the binary SHA-1 digest.
     */
    ret = sha1((const uint8_t*)otp, otpLen, ctx->otpHash);

    if (ret != ERR_OK) {

        /*
         * Clear any partial hash produced by
         * a failed cryptographic operation.
         */
        p = ctx->otpHash;

        for (i = 0u; i < sizeof(ctx->otpHash); ++i)
            p[i] = 0u;

        LOG_TXN("RKI[OTP] hash failed rc=%d", (int)ret);

        return ret;
    }

    ctx->state = RKI_STATE_OTP_HASHED;

    LOG_TXN("RKI[OTP] completed");

    return ERR_OK;
}

void rkiTxnClear(RkiTxnContext* context) {
    if (!context)
        return;

    volatile uint8_t* p = (volatile uint8_t*)context;

    for (size_t i = 0u; i < sizeof(*context); ++i)
        p[i] = 0u;
}

void rkiTxnInit(RkiTxnContext* context) {
    if (!context)
        return;

    rkiTxnClear(context);

    context->state = RKI_STATE_STARTED;
}

static Error_t testRkiContext(void) {
    RkiTxnContext  ctx;
    const uint8_t* p;
    size_t         i;

    rkiTxnInit(&ctx);

    if (ctx.state != RKI_STATE_STARTED || ctx.posPublic.len != 0u) {
        LOG_ERROR("RKI context initialization failed");
        return ERR_NOK;
    }

    memset(ctx.masterTokenHash, 0xA5, sizeof(ctx.masterTokenHash));

    rkiTxnClear(&ctx);

    if (ctx.state != RKI_STATE_IDLE) {
        LOG_ERROR("RKI context state reset failed");
        return ERR_NOK;
    }

    p = (const uint8_t*)&ctx;

    for (i = 0u; i < sizeof(ctx); ++i) {
        if (p[i] != 0u) {
            LOG_ERROR("RKI context memory clearing failed");
            return ERR_NOK;
        }
    }

    LOG_DEBUG("RKI context test passed");

    return ERR_OK;
}