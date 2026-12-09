
#ifdef DEVICE_TRENDITT3RTOS

#include "ped_t3Rtos.h"
#include "sdkPed.h"
#include "utility/arith.h"
#include "common.h"
#include "sdkLog.h"
#include <sdkKey.h>
#include <string.h>
#include "sys/sys.h"

#define KEY_INDEX_MASTER 0

#define TMK_INDEX  0
#define TK_INDEX   1
#define LTAK_INDEX 2
#define TAK_INDEX  3
#define TPK_INDEX  4
#define TDK_INDEX  5
#define TMP_INDEX  6
#define TMH_INDEX  7

typedef struct {
    SDK_PED_KEY_TYPE type;
    uint8_t          index;
} PedKeySlot;

typedef struct {
    PedKeyInfo       keyInfo;
    PedKeyCheckValue checkValue;
} PedKeyWriteContext;

static bool resolveKeySlot(PedKeyRole_t role, PedKeySlot* slot);

static void clearSensitiveMemory(void* data, size_t len) {

    volatile uint8_t* p;

    if (!data)
        return;

    p = (volatile uint8_t*)data;

    while (len > 0u) {
        *p++ = 0u;
        --len;
    }
}

/**
 * Convert application PED key type to SDK key index.
 */
static int convertKeyIndex(PedKeyType_t key) {
    int keyIndex = -1;

    LOG_PED("PED: convertKeyIndex: start type=%d", (int)key);

    switch (key) {
    case PED_KEY_MASTER:
        keyIndex = TMK_INDEX;
        break;
    case PED_KEY_PIN:
        keyIndex = TPK_INDEX;
        break;
    case PED_KEY_DATA:
        keyIndex = TDK_INDEX;
        break;
    case PED_KEY_MAC:
        keyIndex = TAK_INDEX;
        break;
    default:
        LOG_PED("PED: convertKeyIndex: unsupported type=%d", (int)key);
        break;
    }

    LOG_PED("PED: convertKeyIndex: result=%d", keyIndex);
    return keyIndex;
}

static PedErr_t writeKey(const PedKeySlot* source,
                         const PedKeySlot* destination, const uint8_t* key,
                         size_t keyLen, const uint8_t* kcv, size_t kcvLen) {

    PedKeyWriteContext* ctx;
    PedErr_t            result;
    int32_t             sdkResult;

    if (!destination || !key || keyLen != PED_RKI_KEY_LEN) {

        LOG_PED("PED[KEY] invalid arguments");
        return PED_ERR_INPUT;
    }

    if ((!kcv && kcvLen != 0u) || (kcv && kcvLen != PED_KCV_LEN)) {

        LOG_PED("PED[KEY] invalid KCV length");
        return PED_ERR_INPUT;
    }

    if (source && source->type == destination->type &&
        source->index == destination->index) {

        LOG_PED("PED[KEY] source and destination overlap");
        return PED_ERR_INPUT;
    }

    ctx = MEM_ALLOC(sizeof(*ctx));

    if (!ctx) {

        LOG_PED("PED[KEY] allocation failed");
        return PED_ERR_INPUT;
    }

    memset(ctx, 0, sizeof(*ctx));

    ctx->keyInfo.mKeyGroupIndex = 0u;

    if (source) {

        /*
         * Wrapped key injection.
         */
        ctx->keyInfo.mSrcKeyType  = source->type;
        ctx->keyInfo.mSrcKeyIndex = source->index;

        ctx->checkValue.mCheckMode = PED_CHECK_MODE_DES;

    } else {

        /*
         * Plaintext key injection.
         */
        ctx->keyInfo.mSrcKeyType  = 0;
        ctx->keyInfo.mSrcKeyIndex = 0u;

        ctx->checkValue.mCheckMode = PED_CHECK_MODE_PLAIN;
    }

    ctx->keyInfo.mDestKeyType  = destination->type;
    ctx->keyInfo.mDestKeyIndex = destination->index;
    ctx->keyInfo.mDestKeyLen   = (uint8_t)keyLen;

    memcpy(ctx->keyInfo.mDestKey, key, keyLen);

    if (kcv) {

        ctx->checkValue.mCheckMode = PED_CHECK_MODE_DES;

        ctx->checkValue.mCheckBufLen = (uint32_t)kcvLen;

        memcpy(ctx->checkValue.mCheckBuf, kcv, kcvLen);
    }

    LOG_PED("PED[KEY] write srcType=%d srcIndex=%u "
            "dstType=%d dstIndex=%u len=%lu kcvLen=%lu",
            (int)ctx->keyInfo.mSrcKeyType, (unsigned)ctx->keyInfo.mSrcKeyIndex,
            (int)ctx->keyInfo.mDestKeyType,
            (unsigned)ctx->keyInfo.mDestKeyIndex, (unsigned long)keyLen,
            (unsigned long)kcvLen);

    sdkResult = sdkPedWriteKey(&ctx->keyInfo, &ctx->checkValue);

    result = translateSdkErr(sdkResult);

    clearSensitiveMemory(ctx, sizeof(*ctx));

    MEM_FREE(ctx);

    LOG_PED("PED[KEY] write completed sdk=%d rc=%d", (int)sdkResult,
            (int)result);

    return result;
}

static PedErr_t injectPlainKey(Ped* self, PedKeyRole_t destination,
                               const uint8_t* key, size_t keyLen) {

    PedKeySlot slot;

    if (!self || !key || keyLen != PED_RKI_KEY_LEN) {

        LOG_PED("PED[KEY] invalid plain key arguments");
        return PED_ERR_INPUT;
    }

    /*
     * Restrict plaintext imports to the RKI
     * master and temporary data key roles.
     */
    switch (destination) {

    case PED_KEY_ROLE_RKI_MASTER:
    case PED_KEY_ROLE_RKI_STAGED_MASTER:
    case PED_KEY_ROLE_RKI_TMP:
    case PED_KEY_ROLE_RKI_TMH:
        break;

    default:

        LOG_PED("PED[KEY] plain import rejected role=%d", (int)destination);

        return PED_ERR_INPUT;
    }

    if (!resolveKeySlot(destination, &slot))
        return PED_ERR_INPUT;

    LOG_PED("PED[KEY] plain import role=%d", (int)destination);

    return writeKey(NULL, &slot, key, keyLen, NULL, 0u);
}

static PedErr_t injectWrappedKey(Ped* self, PedKeyRole_t source,
                                 PedKeyRole_t destination, const uint8_t* key,
                                 size_t keyLen, const uint8_t* kcv,
                                 size_t kcvLen) {

    PedKeySlot srcSlot;
    PedKeySlot dstSlot;

    if (!self || !key || keyLen != PED_RKI_KEY_LEN) {

        LOG_PED("PED[KEY] invalid wrapped key arguments");

        return PED_ERR_INPUT;
    }

    if (!resolveKeySlot(source, &srcSlot) ||
        !resolveKeySlot(destination, &dstSlot)) {

        return PED_ERR_INPUT;
    }

    /*
     * Only master keys may unwrap working keys.
     */
    if (srcSlot.type != PED_KEY_TDES_TMK) {

        LOG_PED("PED[KEY] invalid source role=%d", (int)source);

        return PED_ERR_INPUT;
    }

    /*
     * Validate the destination key type.
     */
    switch (dstSlot.type) {

    case PED_KEY_TDES_TPK:
    case PED_KEY_TAK:
    case PED_KEY_TDK:
        break;

    default:

        LOG_PED("PED[KEY] invalid destination role=%d", (int)destination);

        return PED_ERR_INPUT;
    }

    LOG_PED("PED[KEY] wrapped import source=%d "
            "destination=%d",
            (int)source, (int)destination);

    return writeKey(&srcSlot, &dstSlot, key, keyLen, kcv, kcvLen);
}

static PedErr_t cryptDataForKey(Ped* self, PedKeyRole_t role,
                                PedCryptMode_t mode, uint8_t* in, size_t inLen,
                                uint8_t* out, size_t outSize) {

    PedKeySlot               slot;
    SDK_PED_ACCOUNT_ALG_MODE sdkMode;
    PedAccountData*          accData;
    PedErr_t                 result;
    int32_t                  sdkResult;

    LOG_PED("PED[CRYPT] begin role=%d mode=%d len=%lu", (int)role, (int)mode,
            (unsigned long)inLen);

    if (!self || !in || !out || inLen == 0u || inLen > 256u ||
        inLen % PED_TDES_BLOCK_LEN != 0u || outSize < inLen) {

        LOG_PED("PED[CRYPT] invalid arguments");
        return PED_ERR_INPUT;
    }

    if (!resolveKeySlot(role, &slot))
        return PED_ERR_INPUT;

    /*
     * Account encryption/decryption must use
     * a data key, not a PIN or MAC key.
     */
    if (slot.type != PED_KEY_TDK) {

        LOG_PED("PED[CRYPT] invalid key role=%d", (int)role);

        return PED_ERR_INPUT;
    }

    switch (mode) {

    case PED_CRYPT_ENCRYPT:

        sdkMode = PED_ACCOUNTALG_TDES_ENC_ECB;
        break;

    case PED_CRYPT_DECRYPT:

        sdkMode = PED_ACCOUNTALG_TDES_DEC_ECB;
        break;

    default:

        LOG_PED("PED[CRYPT] unsupported mode=%d", (int)mode);

        return PED_ERR_INPUT;
    }

    accData = MEM_ALLOC(sizeof(*accData));

    if (!accData) {

        LOG_PED("PED[CRYPT] allocation failed");

        return PED_ERR_INPUT;
    }

    memset(accData, 0, sizeof(*accData));

    result = PED_ERR_INPUT;

    sdkResult = sdkPedEncryptAccountData(0, slot.type, slot.index, sdkMode, 0,
                                         0, in, (uint32_t)inLen, accData);

    if (sdkResult != SDK_PED_OK) {

        LOG_PED("PED[CRYPT] SDK failed rc=%d", (int)sdkResult);

        result = translateSdkErr(sdkResult);

        goto cleanup;
    }

    /*
     * SDK output length is signed.
     * Reject negative and unexpected lengths.
     */
    if (accData->mAccountDataLen <= 0 ||
        (size_t)accData->mAccountDataLen != inLen ||
        (size_t)accData->mAccountDataLen > sizeof(accData->mAccountBlockData)) {

        LOG_PED("PED[CRYPT] invalid SDK output len=%d",
                (int)accData->mAccountDataLen);

        goto cleanup;
    }

    memcpy(out, accData->mAccountBlockData, inLen);

    result = PED_ERR_OK;

cleanup:

    clearSensitiveMemory(accData, sizeof(*accData));

    MEM_FREE(accData);

    LOG_PED("PED[CRYPT] completed role=%d rc=%d", (int)role, (int)result);

    return result;
}

static bool resolveKeySlot(PedKeyRole_t role, PedKeySlot* slot) {

    if (!slot) {
        LOG_PED("PED[KEY] missing slot output");
        return false;
    }

    switch (role) {

    case PED_KEY_ROLE_MASTER:
        slot->type  = PED_KEY_TDES_TMK;
        slot->index = TMK_INDEX;
        break;

    case PED_KEY_ROLE_PIN:
        slot->type  = PED_KEY_TDES_TPK;
        slot->index = TPK_INDEX;
        break;

    case PED_KEY_ROLE_DATA:
        slot->type  = PED_KEY_TDK;
        slot->index = TDK_INDEX;
        break;

    case PED_KEY_ROLE_MAC:
        slot->type  = PED_KEY_TAK;
        slot->index = TAK_INDEX;
        break;

    case PED_KEY_ROLE_RKI_SHARED_MAC:
    case PED_KEY_ROLE_RKI_NMPK:
        slot->type  = PED_KEY_TAK;
        slot->index = LTAK_INDEX;
        break;

    case PED_KEY_ROLE_RKI_MASTER:
        slot->type  = PED_KEY_TDES_TMK;
        slot->index = TK_INDEX;
        break;

    case PED_KEY_ROLE_RKI_TMP:
        slot->type  = PED_KEY_TDK;
        slot->index = TMP_INDEX;
        break;

    case PED_KEY_ROLE_RKI_TMH:
        slot->type  = PED_KEY_TDK;
        slot->index = TMH_INDEX;
        break;

    case PED_KEY_ROLE_RKI_STAGED_NMPK:
    case PED_KEY_ROLE_RKI_STAGED_MASTER:
    default:

        LOG_PED("PED[KEY] unsupported role=%d", (int)role);

        return false;
    }

    LOG_PED("PED[KEY] role=%d type=%d index=%u", (int)role, (int)slot->type,
            (unsigned)slot->index);

    return true;
}

/**
 * Translate SDK PED error to application PED error.
 */
static PedErr_t translateSdkErr(int err) {
    PedErr_t pedErr = PED_ERR_INPUT;

    switch (err) {
    case SDK_PED_OK:
        pedErr = PED_ERR_OK;
        break;
    default:
        LOG_PED("PED: translateSdkErr: unhandled SDK error=%d", err);
        break;
    }

    LOG_PED("PED: translateSdkErr: sdk=%d ped=%d", err, (int)pedErr);

    return pedErr;
}

/**
 * Initialize PED adapter.
 */
static void init(Ped* self) {
    (void)self;
    LOG_PED("PED: init: completed");
}

/**
 * Decrypt account data using TDK.
 *
 * Note: caller must provide sufficient output capacity.
 */
static PedErr_t encryptAccountData(Ped* self, void* buffer, int bufLen,
                                   void* decryptedData) {
    LOG_PED("PED: encryptAccountData: start inputLen=%d", bufLen);

    if (!self || !buffer || !decryptedData || bufLen <= 0) {
        LOG_PED("PED: encryptAccountData: invalid arguments");
        return PED_ERR_INPUT;
    }

    u32            keyGroup = 0;
    u8             keyIndex = TDK_INDEX;
    PedAccountData accData  = {0};

    LOG_PED("PED: encryptAccountData: calling SDK group=%u index=%u",
            (unsigned int)keyGroup, (unsigned int)keyIndex);

    int err = sdkPedEncryptAccountData(keyGroup, PED_KEY_TDK, keyIndex,
                                       PED_ACCOUNTALG_TDES_DEC_ECB, 0, 0,
                                       buffer, bufLen, &accData);

    LOG_PED("PED: encryptAccountData: SDK result=%d", err);

    if (err != SDK_PED_OK) {
        LOG_PED("PED: encryptAccountData: failed");
        return translateSdkErr(err);
    }

    if (accData.mAccountDataLen > sizeof(accData.mAccountBlockData)) {
        LOG_PED("PED: encryptAccountData: invalid SDK output length=%u",
                (unsigned int)accData.mAccountDataLen);
        return PED_ERR_INPUT;
    }

    memcpy(decryptedData, accData.mAccountBlockData, accData.mAccountDataLen);

    LOG_PED("PED: encryptAccountData: success outputLen=%u",
            (unsigned int)accData.mAccountDataLen);

    return PED_ERR_OK;
}

/**
 * Inject a key into secure PED storage.
 *
 * Security:
 *   Never log raw key material.
 */
static PedErr_t injectKey(Ped* self, PedKeyType_t type, uint8_t* key,
                          size_t len) {
    LOG_PED("PED: injectKey: start type=%d length=%u", (int)type,
            (unsigned int)len);

    if (!self || !key || len == 0u) {
        LOG_PED("PED: injectKey: invalid arguments");
        return PED_ERR_INPUT;
    }

    int              result     = 0;
    PedKeyInfo       keyInfo    = {0};
    PedKeyCheckValue checkValue = {0};

    if (len > sizeof(keyInfo.mDestKey)) {
        LOG_PED("PED: injectKey: key exceeds destination capacity");
        return PED_ERR_INPUT;
    }

    switch (type) {
    case PED_KEY_MASTER:
        keyInfo.mSrcKeyType   = 0;
        keyInfo.mDestKeyType  = PED_KEY_TDES_TMK;
        keyInfo.mSrcKeyIndex  = 0;
        keyInfo.mDestKeyIndex = KEY_INDEX_MASTER;
        break;

    case PED_KEY_PIN:
        checkValue.mCheckMode = PED_CHECK_MODE_DES;
        keyInfo.mSrcKeyType   = PED_KEY_TDES_TMK;
        keyInfo.mDestKeyType  = PED_KEY_TDES_TPK;
        keyInfo.mSrcKeyIndex  = KEY_INDEX_MASTER;
        keyInfo.mDestKeyIndex = TPK_INDEX;
        break;

    case PED_KEY_DATA:
        checkValue.mCheckMode = PED_CHECK_MODE_DES;
        keyInfo.mSrcKeyType   = PED_KEY_TDES_TMK;
        keyInfo.mDestKeyType  = PED_KEY_TDK;
        keyInfo.mSrcKeyIndex  = KEY_INDEX_MASTER;
        keyInfo.mDestKeyIndex = TDK_INDEX;
        break;

    case PED_KEY_MAC:
        checkValue.mCheckMode = PED_CHECK_MODE_DES;
        keyInfo.mSrcKeyType   = PED_KEY_TDES_TMK;
        keyInfo.mDestKeyType  = PED_KEY_TAK;
        keyInfo.mSrcKeyIndex  = KEY_INDEX_MASTER;
        keyInfo.mDestKeyIndex = TAK_INDEX;
        break;

    default:
        LOG_PED("PED: injectKey: unsupported key type=%d", (int)type);
        return PED_ERR_INPUT;
    }

    keyInfo.mDestKeyLen = len;
    memcpy(keyInfo.mDestKey, key, len);

    LOG_PED("PED: injectKey: srcType=%d srcIndex=%d "
            "destType=%d destIndex=%d",
            (int)keyInfo.mSrcKeyType, (int)keyInfo.mSrcKeyIndex,
            (int)keyInfo.mDestKeyType, (int)keyInfo.mDestKeyIndex);

    LOG_PED("PED: injectKey: calling sdkPedWriteKey");

    result = sdkPedWriteKey(&keyInfo, &checkValue);

    LOG_PED("PED: injectKey: SDK result=%d", result);

    if (result != SDK_PED_OK) {
        LOG_PED("PED: injectKey: failed type=%d", (int)type);
    } else {
        LOG_PED("PED: injectKey: success type=%d index=%d", (int)type,
                (int)keyInfo.mDestKeyIndex);
    }

    return translateSdkErr(result);
}

/**
 * Retrieve Key Check Value (first 4 bytes).
 */
static PedErr_t getKcv(Ped* self, PedKeyType_t key, char* out, size_t size) {
    LOG_PED("PED: getKcv: start type=%d outputSize=%u", (int)key,
            (unsigned int)size);

    if (!out || size < 4u) {
        LOG_PED("PED: getKcv: invalid output buffer");
        return PED_ERR_INPUT;
    }

    int            result    = 0;
    u32            keyGroup  = 0;
    unsigned char  buffer[8] = {0};
    PedAccountData accData   = {0};

    int keyIdx = convertKeyIndex(key);

    LOG_PED("PED: getKcv: keyIndex=%d", keyIdx);

    switch (keyIdx) {
    case TMK_INDEX:
        result = sdkPedEncryptAccountData(keyGroup, PED_KEY_TDES_TMK, TMK_INDEX,
                                          PED_ACCOUNTALG_TDES_ENC_ECB, 0, 0,
                                          buffer, 8, &accData);
        break;

    case TPK_INDEX:
        result = sdkPedEncryptAccountData(keyGroup, PED_KEY_TDES_TPK, TPK_INDEX,
                                          PED_ACCOUNTALG_TDES_ENC_ECB, 0, 0,
                                          buffer, 8, &accData);
        break;

    case TAK_INDEX:
        result = sdkPedEncryptAccountData(keyGroup, PED_KEY_TAK, TAK_INDEX,
                                          PED_ACCOUNTALG_TDES_ENC_ECB, 0, 0,
                                          buffer, 8, &accData);
        break;

    case TDK_INDEX:
        result = sdkPedEncryptAccountData(keyGroup, PED_KEY_TDK, TDK_INDEX,
                                          PED_ACCOUNTALG_TDES_ENC_ECB, 0, 0,
                                          buffer, 8, &accData);
        break;

    default:
        LOG_PED("PED: getKcv: invalid key index=%d", keyIdx);
        return PED_ERR_INPUT;
    }

    LOG_PED("PED: getKcv: SDK result=%d", result);

    if (result != SDK_PED_OK) {
        LOG_PED("PED: getKcv: failed keyIndex=%d", keyIdx);
        return translateSdkErr(result);
    }

    if (accData.mAccountDataLen < 4u) {
        LOG_PED("PED: getKcv: insufficient SDK output length=%u",
                (unsigned int)accData.mAccountDataLen);
        return PED_ERR_INPUT;
    }

    memcpy(out, accData.mAccountBlockData, 4u);

    LOG_PED("PED: getKcv: success keyIndex=%d kcvLen=4", keyIdx);

    return PED_ERR_OK;
}

/**
 * Enter secure PIN entry mode.
 */
static PedErr_t enterPinEntryMode(Ped* self) {
    LOG_PED("PED: enterPinEntryMode: start");

    if (!self) {
        LOG_PED("PED: enterPinEntryMode: NULL self");
        return PED_ERR_INPUT;
    }

    u32              keyGroup   = 0;
    SDK_PED_KEY_TYPE pedKeyType = PED_KEY_TDES_TPK;
    SDK_PED_PIN_MODE pedPinMode = PED_PIN_ISO_9564_0;

    LOG_PED("PED: enterPinEntryMode: keyIndex=%d "
            "minLen=%d maxLen=%d timeout=%d",
            TPK_INDEX, PIN_MIN_LEN, PIN_MAX_LEN, PED_PIN_ENTRY_TIME_OUT);

    int32_t ret = sdkPedEnterPinInputMode(keyGroup, pedKeyType, TPK_INDEX,
                                          pedPinMode, 0, PIN_MIN_LEN,
                                          PIN_MAX_LEN, PED_PIN_ENTRY_TIME_OUT);

    LOG_PED("PED: enterPinEntryMode: SDK result=%d", (int)ret);

    return translateSdkErr(ret);
}

/**
 * Exit secure PIN entry mode.
 */
static PedErr_t exitPinEntryMode(Ped* self) {
    LOG_PED("PED: exitPinEntryMode: start");

    if (!self) {
        LOG_PED("PED: exitPinEntryMode: NULL self");
        return PED_ERR_INPUT;
    }

    int ret = sdkPedExitPinInputMode();

    LOG_PED("PED: exitPinEntryMode: SDK result=%d", ret);

    return translateSdkErr(ret);
}

/**
 * Retrieve encrypted PIN block.
 *
 * Security:
 *   Never log PAN, PIN, or encrypted PIN block.
 */
static PedErr_t getPinBlock(Ped* self, char* pan, char* out, size_t len) {
    LOG_PED("PED: getPinBlock: start outputCapacity=%u", (unsigned int)len);

    if (!self || !pan || !out) {
        LOG_PED("PED: getPinBlock: invalid arguments");
        return PED_ERR_INPUT;
    }

    size_t panLen = strlen(pan);

    if (panLen < 13u) {
        LOG_PED("PED: getPinBlock: invalid PAN length");
        return PED_ERR_INPUT;
    }

    u8              dataIn[8]    = {0};
    PedPinBlockData pinBlockData = {0};

    /* ISO 9564 format 0: 12 PAN digits excluding check digit. */
    const char* panDigits = pan + panLen - 13u;

    for (size_t i = 0u; i < 12u; ++i) {
        if (panDigits[i] < '0' || panDigits[i] > '9') {
            LOG_PED("PED: getPinBlock: invalid PAN digit");
            return PED_ERR_INPUT;
        }
    }

    ascToBcd(dataIn + 2, panDigits, 12);

    LOG_PED("PED: getPinBlock: calling sdkPedGetPinBlock "
            "keyIndex=%d mode=ISO9564_0",
            TPK_INDEX);

    int ret =
        sdkPedGetPinBlock(0, PED_KEY_TDES_TPK, TPK_INDEX, PED_PIN_ISO_9564_0, 0,
                          dataIn, 8, &pinBlockData);

    LOG_PED("PED: getPinBlock: SDK result=%d", ret);

    if (ret != SDK_PED_OK) {
        LOG_PED("PED: getPinBlock: SDK failed");
        return translateSdkErr(ret);
    }

    if (pinBlockData.mPinBlockDataLen > len ||
        pinBlockData.mPinBlockDataLen > sizeof(pinBlockData.mPinbBockData)) {

        LOG_PED("PED: getPinBlock: insufficient/invalid buffer "
                "required=%u capacity=%u",
                (unsigned int)pinBlockData.mPinBlockDataLen, (unsigned int)len);

        return PED_ERR_INPUT;
    }

    memcpy(out, pinBlockData.mPinbBockData, pinBlockData.mPinBlockDataLen);

    LOG_PED("PED: getPinBlock: success blockLen=%u",
            (unsigned int)pinBlockData.mPinBlockDataLen);

    return PED_ERR_OK;
}
/**
 * Poll PED keypad.
 *
 * Log only recognized control events to avoid flooding
 * the trace during polling or exposing PIN entry data.
 */
static PedKeyEv_t poll(Ped* self) {
    (void)self;

    PedKeyEv_t    pkey;
    SDK_KEY_VALUE key = sdkKeyGet();

    switch (key) {
    case KEY_VALUE_CLEAR:
        pkey = PED_KEY_EV_CLEAR;
        LOG_PED("PED: poll: CLEAR event");
        break;

    case KEY_VALUE_UP:
        pkey = PED_KEY_EV_DIGIT;
        LOG_PED("PED: poll: DIGIT event");
        break;

    case KEY_VALUE_ENTER:
        pkey = PED_KEY_EV_ENTER;
        LOG_PED("PED: poll: ENTER event");
        break;

    case KEY_VALUE_ESC:
        pkey = PED_KEY_EV_CANCEL;
        LOG_PED("PED: poll: CANCEL event");
        break;

    default:
        pkey = PED_KEY_EV_NONE;
        break;
    }

    return pkey;
}

static PedErr_t getMacForKey(Ped* self, PedKeyRole_t role,
                             PedMacAlg_t algorithm, const uint8_t* in,
                             size_t inLen, uint8_t* out, size_t outSize) {

    PedKeySlot       slot;
    SDK_PED_MAC_MODE mode;
    PedMacData*      macData;
    PedErr_t         result;
    int32_t          sdkResult;

    LOG_PED("PED[MAC] begin role=%d alg=%d len=%lu", (int)role, (int)algorithm,
            (unsigned long)inLen);

    if (!self || !in || !out || inLen == 0u || inLen > UINT32_MAX ||
        outSize < PED_MAC_LEN) {

        LOG_PED("PED[MAC] invalid arguments");
        return PED_ERR_INPUT;
    }

    /*
     * Resolve the logical key role.
     */
    if (!resolveKeySlot(role, &slot)) {

        LOG_PED("PED[MAC] unsupported key role=%d", (int)role);

        return PED_ERR_INPUT;
    }

    /*
     * Only MAC keys may be used here.
     */
    if (slot.type != PED_KEY_TAK) {

        LOG_PED("PED[MAC] invalid key type=%d", (int)slot.type);

        return PED_ERR_INPUT;
    }

    switch (algorithm) {

    case PED_MAC_ALG_X99:
        mode = PED_MAC_X99;
        break;

    case PED_MAC_ALG_X919:
        mode = PED_MAC_X919;
        break;

    default:

        LOG_PED("PED[MAC] unsupported algorithm=%d", (int)algorithm);

        return PED_ERR_INPUT;
    }

    /*
     * Allocate temporary SDK output structure.
     */
    macData = MEM_ALLOC(sizeof(*macData));

    if (!macData) {

        LOG_PED("PED[MAC] allocation failed");

        return PED_ERR_INPUT;
    }

    memset(macData, 0, sizeof(*macData));

    result = PED_ERR_INPUT;

    /*
     * Generate MAC inside PED.
     */
    sdkResult = sdkPedGetMac(0, slot.type, slot.index, mode, 0, 0, in,
                             (uint32_t)inLen, macData);

    if (sdkResult != SDK_PED_OK) {

        LOG_PED("PED[MAC] SDK failed rc=%d", (int)sdkResult);

        result = translateSdkErr(sdkResult);

        goto cleanup;
    }

    if (macData->mMacDataLen != PED_MAC_LEN) {

        LOG_PED("PED[MAC] invalid output length=%d", (int)macData->mMacDataLen);

        goto cleanup;
    }

    memcpy(out, macData->mMacBlockData, PED_MAC_LEN);

    result = PED_ERR_OK;

cleanup:

    clearSensitiveMemory(macData, sizeof(*macData));

    MEM_FREE(macData);

    LOG_PED("PED[MAC] completed role=%d rc=%d", (int)role, (int)result);

    return result;
}

/**
 * Generate MAC using TAK.
 *
 * Security:
 *   Never log raw MAC or input data.
 *
 * Note: caller must provide sufficient output capacity.
 */
static PedErr_t getMac(Ped* self, size_t keyLen, uint8_t* in, size_t inLen,
                       uint8_t* out) {
    PedMacAlg_t algorithm;

    switch (keyLen) {

    case 8u:
        algorithm = PED_MAC_ALG_X99;
        break;

    case 16u:
        algorithm = PED_MAC_ALG_X919;
        break;

    default:
        return PED_ERR_INPUT;
    }

    return getMacForKey(self, PED_KEY_ROLE_MAC, algorithm, in, inLen, out,
                        PED_MAC_LEN);
}

/**
 * Initialize Trendit T3 RTOS PED implementation.
 */
OOP_CTOR(PedT3Rtos) {
    LOG_PED("PED: PedT3Rtos constructor: start");

    self->base.vtable.init               = init;
    self->base.vtable.injectKey          = injectKey;
    self->base.vtable.enterPinEntryMode  = enterPinEntryMode;
    self->base.vtable.exitPinEntryMode   = exitPinEntryMode;
    self->base.vtable.getPinBlock        = getPinBlock;
    self->base.vtable.getMac             = getMac;
    self->base.vtable.poll               = poll;
    self->base.vtable.getKcv             = getKcv;
    self->base.vtable.encryptAccountData = encryptAccountData;
    self->base.vtable.getMacForKey       = getMacForKey;
    self->base.vtable.injectPlainKey     = injectPlainKey;
    self->base.vtable.injectWrappedKey   = injectWrappedKey;
    self->base.vtable.cryptDataForKey    = cryptDataForKey;

    LOG_PED("PED: PedT3Rtos constructor: completed");
}

#endif /* DEVICE_TRENDITT3RTOS */
