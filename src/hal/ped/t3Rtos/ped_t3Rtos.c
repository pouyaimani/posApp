
#ifdef DEVICE_TRENDITT3RTOS

#include "ped_t3Rtos.h"
#include "sdkPed.h"
#include "utility/arith.h"
#include "common.h"
#include "sdkLog.h"
#include <sdkKey.h>
#include <string.h>

#define KEY_INDEX_MASTER 0

#define TMK_INDEX  0
#define TK_INDEX   1
#define LTAK_INDEX 2
#define TAK_INDEX  3
#define TPK_INDEX  4
#define TDK_INDEX  5
#define TMP_INDEX  6
#define TMH_INDEX  7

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

static bool resolveMacKeyIndex(PedKeyRole_t role, uint8_t* index) {
    if (!index)
        return false;

    switch (role) {

    case PED_KEY_ROLE_MAC:
        *index = TAK_INDEX;
        return true;

        /*
         * RKI roles will be enabled after the secure
         * key-slot allocation has been finalized.
         */

    default:
        return false;
    }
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
    if (!self || !in || !out || inLen == 0u || inLen > UINT32_MAX ||
        outSize < PED_MAC_LEN) {

        return PED_ERR_INPUT;
    }

    uint8_t keyIndex;

    if (!resolveMacKeyIndex(role, &keyIndex))
        return PED_ERR_INPUT;

    SDK_PED_MAC_MODE mode;

    switch (algorithm) {

    case PED_MAC_ALG_X99:
        mode = PED_MAC_X99;
        break;

    case PED_MAC_ALG_X919:
        mode = PED_MAC_X919;
        break;

    default:
        return PED_ERR_INPUT;
    }

    PedMacData macData = {0};

    int32_t result = sdkPedGetMac(0, PED_KEY_TAK, keyIndex, mode, 0, 0, in,
                                  (uint32_t)inLen, &macData);

    if (result != SDK_PED_OK)
        return translateSdkErr(result);

    if (macData.mMacDataLen != PED_MAC_LEN)
        return PED_ERR_INPUT;

    memcpy(out, macData.mMacBlockData, PED_MAC_LEN);

    return PED_ERR_OK;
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

    LOG_PED("PED: PedT3Rtos constructor: completed");
}

#endif /* DEVICE_TRENDITT3RTOS */
