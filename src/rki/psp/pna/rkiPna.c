#include "rkiPna.h"
#include "pspCfg.h"

#if PSP_SELECTED == PSP_PNA

#include <string.h>

#include "common.h"
#include "logger.h"
#include "ecc/ecc.h"
#include "rkiPnaBootstrap.h"
#include "sys/sys.h"

#define RKI_PNA_PUBLIC_BUF_SIZE 100u

typedef struct {
    ECCPoint publicPoint;
    char     encoded[RKI_PNA_PUBLIC_BUF_SIZE];
} RkiPnaEccTemp;

typedef struct {
    bn privateKey;
} RkiPnaContext;

typedef struct {
    ECCPoint switchSeed;
    uint8_t  macKey[RKI_KEY_LEN];
    uint8_t  masterKey[RKI_KEY_LEN];
} RkiPnaDeriveTemp;

static void clearMemory(void* data, size_t len) {

    volatile uint8_t* p;

    if (!data)
        return;

    p = (volatile uint8_t*)data;

    while (len > 0u) {
        *p++ = 0u;
        --len;
    }
}

Error_t rkiPnaInit(RkiTxnContext* ctx) {

    RkiPnaContext* pna;

    if (!ctx)
        return ERR_NULL_PARAMETER;

    if (ctx->state != RKI_STATE_STARTED || ctx->pspContext != NULL) {

        return ERR_NOK;
    }

    pna = MEM_ALLOC(sizeof(*pna));

    if (!pna) {

        LOG_TXN("RKI[PNA] allocation failed");

        return ERR_MEMORY_ALLOCATION;
    }

    memset(pna, 0, sizeof(*pna));

    ctx->pspContext = pna;

    LOG_TXN("RKI[PNA] initialized");

    return ERR_OK;
}

void rkiPnaDeinit(RkiTxnContext* ctx) {

    RkiPnaContext* pna;

    if (!ctx || !ctx->pspContext)
        return;

    pna = (RkiPnaContext*)ctx->pspContext;

    ctx->pspContext = NULL;

    clearMemory(pna, sizeof(*pna));

    MEM_FREE(pna);

    LOG_TXN("RKI[PNA] deinitialized");
}

Error_t rkiPnaPrepareEcc(RkiTxnContext* ctx) {

    RkiPnaContext* pna;
    size_t         publicLen;
    Error_t        ret;

    if (!ctx || !ctx->pspContext)
        return ERR_NULL_PARAMETER;

    if (ctx->state != RKI_STATE_OTP_HASHED) {

        LOG_TXN("RKI[PNA] invalid preparation state");

        return ERR_NOK;
    }

    pna = (RkiPnaContext*)ctx->pspContext;

    clearMemory(&pna->privateKey, sizeof(pna->privateKey));

    memset(&ctx->posPublic, 0, sizeof(ctx->posPublic));

    publicLen = 0u;

    ret = generatePublicKey(&pna->privateKey, ctx->posPublic.data,
                            RKI_PUBLIC_MAX_LEN, &publicLen);

    if (ret != ERR_OK)
        goto failed;

    if (publicLen == 0u || publicLen > RKI_PUBLIC_MAX_LEN) {

        ret = ERR_NOK;

        goto failed;
    }

    ctx->posPublic.len = publicLen;

    ctx->posPublic.data[publicLen] = '\0';

    ctx->state = RKI_STATE_ECC_READY;

    LOG_TXN("RKI[PNA] ECC preparation completed");

    return ERR_OK;

failed:

    clearMemory(&pna->privateKey, sizeof(pna->privateKey));

    clearMemory(&ctx->posPublic, sizeof(ctx->posPublic));

    LOG_TXN("RKI[PNA] ECC preparation failed rc=%d", (int)ret);

    return ret;
}

static Error_t generatePublicKey(bn* privateKey, uint8_t* encoded,
                                 size_t capacity, size_t* encodedLen) {

    RkiPnaEccTemp* temp;
    size_t         len;
    Error_t        result;

    if (!privateKey || !encoded || !encodedLen)
        return ERR_NULL_PARAMETER;

    *encodedLen = 0u;

    if (capacity == 0u)
        return ERR_BAD_PARAMETER;

    temp = MEM_ALLOC(sizeof(*temp));

    if (!temp)
        return ERR_MEMORY_ALLOCATION;

    memset(temp, 0, sizeof(*temp));

    result = ERR_NOK;

    /*
     * Generate the terminal ECC key pair.
     */
    Initiate_KeyAgreement(&temp->publicPoint, privateKey);

    /*
     * Encode the public point using the
     * PNA-specific compression algorithm.
     */
    CompressPoint(&temp->publicPoint, temp->encoded);

    /*
     * Determine encoded length without
     * reading beyond the temporary buffer.
     */
    len = 0u;

    while (len < sizeof(temp->encoded) && temp->encoded[len] != '\0') {

        ++len;
    }

    if (len == 0u || len >= sizeof(temp->encoded) || len > capacity) {

        LOG_TXN("RKI[PNA] invalid public key length");

        goto cleanup;
    }

    memcpy(encoded, temp->encoded, len);

    *encodedLen = len;

    result = ERR_OK;

cleanup:

    clearMemory(temp, sizeof(*temp));

    MEM_FREE(temp);

    if (result != ERR_OK) {

        clearMemory(privateKey, sizeof(*privateKey));
    }

    LOG_TXN("RKI[PNA] generate public key rc=%d", (int)result);

    return result;
}

Error_t rkiPnaPrepare(RkiTxnContext* ctx) {

    Error_t ret;

    if (!ctx || !ctx->pspContext)
        return ERR_NULL_PARAMETER;

    if (ctx->state != RKI_STATE_OTP_HASHED) {

        LOG_TXN("RKI[PNA] invalid preparation state");

        return ERR_NOK;
    }

    LOG_TXN("RKI[PNA] preparation started");

    /*
     * Generate the terminal ECC key pair.
     */
    ret = rkiPnaPrepareEcc(ctx);

    if (ret != ERR_OK) {

        LOG_TXN("RKI[PNA] ECC failed rc=%d", (int)ret);

        return ret;
    }

    /*
     * Prepare the initial authentication key.
     */
    ret = rkiPnaBootstrapPrepare();

    if (ret != ERR_OK) {

        LOG_TXN("RKI[PNA] bootstrap failed rc=%d", (int)ret);

        return ret;
    }

    ctx->state = RKI_STATE_PREPARED;

    LOG_TXN("RKI[PNA] preparation completed");

    return ERR_OK;
}

#endif