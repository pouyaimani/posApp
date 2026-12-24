/* Application trace revision (diagnostics only): Transaction routing and response callbacks. Common response validation
 * belongs to isoResponse.c; SDK side effects are not assumed atomic.
 * Failure diagnostics use the existing ISO8583 logger category.
 */
#include "isoHandler.h"
#include "sys/sys.h"
#include "settings/settings.h"
#include "ped/ped.h"
#include "utility/ltv.h"
#include "utility/utility.h"
#include "utility/arith.h"
#include "magReader/magReader.h"
#include "isoHelper.h"
#include "isoResponseFields.h"
#include "logger.h"

/*********************************************************************************************
 *                                                                                           *
 *                                      Helpers
 *                                                                                           *
 ********************************************************************************************/

/* Contract: Legacy uncalled authentication helper retained unchanged. Its old API and
 * cryptographic behavior are not validated by this diagnostic-only revision;
 * do not enable it as a new verification path.
 */
static int8_t compareMac(int keyIndex, char* data) {
    RETURN_VALUE_IF_NULL(data, ;, ERR_NULL_PARAMETER);
    uint16_t packedSize          = data[0] * 256 + data[1];
    packedSize                   = packedSize - 5; // without header
    const size_t packBufTempSize = 2048;
    if (packedSize > packBufTempSize) {
        LOG_ISO("%s: invalid temporary message length, rc=%d", __func__, (int)ERR_NOK);
        return ERR_NOK;
    }

    DL_UINT8* packBufTemp = MEM_ALLOC(packBufTempSize);
    RETURN_VALUE_IF_NULL(packBufTemp, ;, ERR_NOK);
    memset(packBufTemp, 0x00, packBufTempSize);
    memcpy(packBufTemp, data + 7, packedSize);

    DEFINE_BYTE_ARRAY(mac, 9);
    DEFINE_BYTE_ARRAY(asciiMac, 9);
    size_t length = sizeof(mac);
    IsoStatus_t status = iso8583()->getBin(ELEMENT_MAC_2, mac, &length);
    if (status == ISO_ERR_FIELD_NOT_EXIST) {
        length = sizeof(mac);
        status = iso8583()->getBin(ELEMENT_MAC, mac, &length);
    }
    if (status != ISO_OK || length != LEN_MAX_ISO_MAC) {
        LOG_ISO("mac:::::::::NO MAC !!!!");
        MEM_FREE(packBufTemp);
        LOG_ISO("%s: local message validation failed, rc=%d", __func__, (int)ERR_NOK);
        return ERR_NOK;
    }
    LOG_ISO("[mac (%d)] [%s]", length, mac);
    // pedGetMacAscii(keyIndex, 16, packBufTemp, packedSize - 8, (char
    // *)asciiMac);
    MEM_FREE(packBufTemp);
    int8_t macCompare = memcmp(mac, asciiMac, 8);
    if (macCompare != 0) {
        LOG_ISO("mac:::::::::check mac failed !!!!");
        LOG_ISO("%s: local verification failed, rc=%d", __func__, (int)ERR_NOK);
        return ERR_NOK;
    }
    LOG_ISO("mac:::::::::check mac succeed !!!!");
    return ERR_OK;
}

/* Contract: Preserve the existing SDK key-handling sequence and local result checking.
 * Temporary buffers are released by the existing cleanup path; no new key-
 * processing or authentication behavior is added.
 */
static Error_t setWorkingKeys() {
    const size_t keysSize = 512;
    uint8_t*     keys     = MEM_ALLOC(keysSize);
    RETURN_VALUE_IF_NULL(keys, ;, ERR_NOK);
    memset(keys, 0x00, keysSize);

    Error_t     result = ERR_NOK;
    size_t      size   = keysSize;
    IsoStatus_t ret =
        iso8583()->getBin(ELEMENT_RESERVED_PRIVATE_62, keys, &size);
    if (ret != ISO_OK)
        goto cleanup;
    LOG_ISO("Keys length = %d, keys = %s", size, keys);
    DEFINE_BYTE_ARRAY(tmpKey, 16);
    int keyLen = 16;
    /* Do not consume a partial field as if all components were present. */
    if (size < 3u * (size_t)keyLen)
        goto cleanup;
    memcpy(tmpKey, keys, keyLen);
    PedErr_t pinKeyErr = ped()->injectPinKey(tmpKey, keyLen);
    memset(tmpKey, 0x00, sizeof(tmpKey));
    memcpy(tmpKey, keys + keyLen, keyLen);
    PedErr_t macKeyErr = ped()->injectMacKey(tmpKey, keyLen);
    memset(tmpKey, 0x00, sizeof(tmpKey));
    memcpy(tmpKey, keys + (2 * keyLen), keyLen);
    PedErr_t dataKeyErr = ped()->injectDataKey(tmpKey, keyLen);
    if (pinKeyErr == PED_ERR_OK && macKeyErr == PED_ERR_OK &&
        dataKeyErr == PED_ERR_OK) {
        result = ERR_OK;
    }

cleanup:
    /* Clear working key material before returning it to the heap. */
    for (size_t i = 0; i < keysSize; ++i)
        ((volatile uint8_t*)keys)[i] = 0;
    MEM_FREE(keys);
    if (result != ERR_OK) {
        LOG_ISO("%s: SDK operation failed, rc=%d", __func__, (int)result);
    }
    return result;
}

/* Read an optional IIN into staging storage. An absent value must not
   overwrite an already configured identifier. */
/* Contract: Read the optional numeric IIN into staging storage, preserving leading
 * zeros. Missing field leaves present false; malformed or oversized data fails
 * locally.
 */
static Error_t readIinData(char* out, size_t capacity, bool* present) {
    *present = false;
    IsoStatus_t status = iso8583()->getStr(ELEMENT_ACQUIRING_INSTITUTION_ID,
                                          out, capacity);
    if (status == ISO_ERR_FIELD_NOT_EXIST) {
        return ERR_OK;
    }
    if (status != ISO_OK || out[0] == '\0') {
        LOG_ISO("%s: invalid acquiring identifier, rc=%d", __func__, (int)ERR_NOK);
        return ERR_NOK;
    }
    /* Preserve leading zeros in the numeric identifier. */
    for (size_t i = 0; out[i] != '\0'; ++i)
        if (out[i] < '0' || out[i] > '9') {
            LOG_ISO("%s: invalid identifier format, rc=%d", __func__, (int)ERR_NOK);
            return ERR_NOK;
        }
    *present = true;
    return ERR_OK;
}

/* Contract: Read a required identifier within its actual destination capacity. Reject
 * missing or entirely blank values; preserve existing field representation.
 */
static bool readRequiredId(uint16_t field, char* out, size_t capacity) {
    if (iso8583()->getStr(field, out, capacity) != ISO_OK) {
        return false;
    }
    for (size_t i = 0; out[i] != '\0'; ++i)
        if (out[i] != ' ') {
            return true;
        }
    return false;
}

#define KAHROBA_F116_HEADER_LEN 12u

/**
 * @brief Extract the masked PAN from ISO8583 Field 116.
 *
 * Format:
 *   [12-character header][variable-length masked PAN]
 *
 * @return true on successful extraction.
 */
/* Contract: Validate the existing profile-specific DE116 text span and destination
 * capacity before copying a permitted masked representation. Input may not
 * overlap the destination.
 */
static bool extractKahrobaPan(const char* field116, size_t fieldLen, char* pan,
                              size_t panSize) {
    if (!field116 || !pan) {
        return false;
    }

    if (fieldLen < KAHROBA_F116_HEADER_LEN) {
        return false;
    }

    size_t panLen = fieldLen - KAHROBA_F116_HEADER_LEN;

    if (panLen < LEN_MIN_PAN || panLen > LEN_MAX_PAN || panSize <= panLen) {
        return false;
    }

    const char* source = field116 + KAHROBA_F116_HEADER_LEN;

    for (size_t i = 0; i < panLen; ++i) {
        char c = source[i];

        if ((c < '0' || c > '9') && c != '*') {
            return false;
        }
    }

    memcpy(pan, source, panLen);
    pan[panLen] = '\0';

    return true;
}

/*********************************************************************************************
 *                                                                                           *
 *                                   Builder/Parsers
 *                                                                                           *
 ********************************************************************************************/

/* Contract: Validate required terminal ID, process optional merchant information, and
 * invoke the existing SDK operation. Publish terminal ID only after success;
 * external effects are not guaranteed atomic.
 */
static Error_t isoParseLogOnResponse(TxnData* txn, ByteArray* buf) {
    /*
     MASTER		917862ab54de7c916091b5c9a7de0189
     PIN		d15d58bb29135b15f56025b2accc027f
     MAC		f876114e0cf7c40dbeaf75b785accf0c
     DATA		498de4bc8b32a43369ebdbaab20b8e0b
    */
#if defined CHECK_LOGON_MAC
    result = compareMac(&isoMsg, packBufTemp, TAK_INDEX, packedSize);
    if (result != SDK_OK) {
        LOG_ISO("%s: SDK operation failed, rc=%d", __func__, (int)result);
        return result;
    }
#endif
    if (!txn || !settings()) {
        LOG_ISO("%s: missing transaction or settings, rc=%d", __func__, (int)ERR_NULL_PARAMETER);
        return ERR_NULL_PARAMETER;
    }
    char terminalId[sizeof(settings()->terminal.terminalId)] = {0};
    if (!readRequiredId(ELEMENT_TERMINAL_ID, terminalId, sizeof terminalId)) {
        LOG_ISO("%s: required terminal identifier invalid, rc=%d", __func__, (int)ERR_NOK);
        return ERR_NOK;
    }

    Error_t result = isoDecodeMerchantField(txn, true);
    if (result != ERR_OK) {
        LOG_ISO("%s: merchant data processing failed, rc=%d", __func__, (int)result);
        return result;
    }

    /* Keep the pre-existing working-key SDK calls. Publish the terminal
       identifier only after the existing key handler reports success. */
    result = setWorkingKeys();
    if (result != ERR_OK) {
        LOG_ISO("%s: SDK operation failed, rc=%d", __func__, (int)result);
        return result;
    }
    memset(settings()->terminal.terminalId, 0, sizeof terminalId);
    memcpy(settings()->terminal.terminalId, terminalId, strlen(terminalId) + 1u);
    LOG_DEBUG("terminal number = %s", settings()->terminal.terminalId);
    return ERR_OK;
}

/* Contract: Stage required merchant ID and optional IIN, then process optional DE48.
 * Publish settings and configuration flag only after successful local
 * processing.
 */
static Error_t isoParseCfgResponse(TxnData* txn, ByteArray* buf) {
    /*
     MASTER		917862ab54de7c916091b5c9a7de0189
     PIN		d15d58bb29135b15f56025b2accc027f
     MAC		f876114e0cf7c40dbeaf75b785accf0c
     DATA		498de4bc8b32a43369ebdbaab20b8e0b
    */
#if defined CHECK_LOGON_MAC
    result = compareMac(&isoMsg, packBufTemp, TAK_INDEX, packedSize);
    if (result != SDK_OK) {
        LOG_ISO("%s: SDK operation failed, rc=%d", __func__, (int)result);
        return result;
    }
#endif
    if (!txn || !settings()) {
        LOG_ISO("%s: missing transaction or settings, rc=%d", __func__, (int)ERR_NULL_PARAMETER);
        return ERR_NULL_PARAMETER;
    }
    char iin[sizeof(settings()->terminal.acquirerIIN)] = {0};
    char merchantId[sizeof(settings()->terminal.merchantId)] = {0};
    bool hasIin;
    Error_t result = readIinData(iin, sizeof iin, &hasIin);
    if (result != ERR_OK) {
        LOG_ISO("%s: acquiring identifier processing failed, rc=%d", __func__, (int)result);
        return result;
    }
    if (!readRequiredId(ELEMENT_CARD_ACCEPTOR_ID, merchantId, sizeof merchantId)) {
        LOG_ISO("%s: required merchant identifier invalid, rc=%d", __func__, (int)ERR_NOK);
        return ERR_NOK;
    }

    result = isoDecodeMerchantField(txn, true);
    if (result != ERR_OK) {
        LOG_ISO("%s: merchant data processing failed, rc=%d", __func__, (int)result);
        return result;
    }

    if (hasIin) {
        memset(settings()->terminal.acquirerIIN, 0, sizeof iin);
        memcpy(settings()->terminal.acquirerIIN, iin, strlen(iin) + 1u);
    }
    memset(settings()->terminal.merchantId, 0, sizeof merchantId);
    memcpy(settings()->terminal.merchantId, merchantId, strlen(merchantId) + 1u);
    LOG_ISO("Merchant Id = %s", settings()->terminal.merchantId);
    // compareMac(TAK_INDEX, buf);
    settings()->terminal.isCfgDone = true;
    return ERR_OK;
}

/* Contract: No route-specific processing is required. The common response orchestrator
 * has already checked framing, correlation and the host response code.
 */
static Error_t isoParseDefault(TxnData* txn, ByteArray* buf) {
    return ERR_OK;
}

/* Contract: Apply only the current transaction-specific optional purchase metadata.
 * Preserve the existing generic purchase behavior and never infer approval
 * from this callback alone.
 */
static Error_t isoParsePurchase(TxnData* txn, ByteArray* buf) {
    if (txn->core.txnType == TXN_KAHROBA_PURCHASE) {
        DEFINE_STRING(feild, 128);
        IsoStatus_t status = iso8583()->getStr(
            ELEMENT_RESERVED_NATIONAL_116, feild, sizeof(feild));
        if (status == ISO_OK) {
            if (!extractKahrobaPan(feild, strlen(feild), txn->core.pan,
                                   sizeof(txn->core.pan))) {
                LOG_ISO("%s: response field conversion failed, rc=%d", __func__, (int)ERR_NOK);
                return ERR_NOK;
            }
            LOG_ISO("Parser: Kahroba extracted pan = %s", txn->core.pan);
            return ERR_OK;
        }
        LOG_ISO("Parser: failed to extracted pan for kahroba purchase");
        if (status != ISO_ERR_FIELD_NOT_EXIST) {
            LOG_ISO("%s: required response field read failed, rc=%d", __func__, (int)ERR_NOK);
            return ERR_NOK;
        }
    }
    return ERR_OK;
}

/* Contract: Stage checked DE54/DE4 amounts and any optional returned metadata, then
 * process merchant data. Commit the balance union only after all local checks
 * succeed.
 */
static Error_t isoParseBalanceResponse(TxnData* txn, ByteArray* buf) {
    (void)buf;
    if (!txn) {
        LOG_ISO("%s: missing transaction data, rc=%d", __func__, (int)ERR_NULL_PARAMETER);
        return ERR_NULL_PARAMETER;
    }
    IsoBalanceAmounts amounts;
    Error_t result = isoReadBalanceAmounts(iso8583(), &amounts);
    if (result != ERR_OK) {
        LOG_ISO("%s: balance amount processing failed, rc=%d", __func__, (int)result);
        return result;
    }

    /* Stage any optional returned PAN; preserve request PAN if absent. */
    char pan[sizeof(txn->core.pan)] = {0};
    bool hasPan = false;
    if (txn->core.txnType == TXN_KAHROBA_BALANCE) {
        IsoStatus_t status = iso8583()->getStr(ELEMENT_PAN, pan, sizeof pan);
        if (status == ISO_OK) {
            size_t len = strlen(pan);
            if (len < LEN_MIN_PAN || len > LEN_MAX_PAN) {
                LOG_ISO("%s: response identifier length invalid, rc=%d", __func__, (int)ERR_NOK);
                return ERR_NOK;
            }
            for (size_t i = 0; i < len; ++i)
                if ((pan[i] < '0' || pan[i] > '9') && pan[i] != '*') {
                    LOG_ISO("%s: response identifier format invalid, rc=%d", __func__, (int)ERR_NOK);
                    return ERR_NOK;
                }
            hasPan = true;
        } else {
            LOG_ISO("Parser: failed to extracted pan for kahroba purchase");
            if (status != ISO_ERR_FIELD_NOT_EXIST) {
                LOG_ISO("%s: response field read failed, rc=%d", __func__, (int)ERR_NOK);
                return ERR_NOK;
            }
        }
    }

    result = isoDecodeMerchantField(txn, true);
    if (result != ERR_OK) {
        LOG_ISO("%s: merchant data processing failed, rc=%d", __func__, (int)result);
        return result;
    }

    if (hasPan) {
        memset(txn->core.pan, 0, sizeof txn->core.pan);
        memcpy(txn->core.pan, pan, strlen(pan) + 1u);
        LOG_ISO("Parser: Kahroba extracted pan = %s", txn->core.pan);
    }
    txn->extention.balance.available = amounts.available;
    txn->extention.balance.ledger = amounts.ledger;
    if (amounts.fromAdditionalAmounts) {
        LOG_ISO("Parser: balance txn amount is in Bit 54. available = %llu, ledger = %llu",
                (unsigned long long)amounts.available, (unsigned long long)amounts.ledger);
    } else {
        LOG_ISO("Parser: balance txn amount is in Bit 4. available = %llu",
                (unsigned long long)amounts.available);
    }
    return ERR_OK;
}

/* Contract: Delegate optional DE48 parsing to the staged merchant decoder. Propagate its
 * local error without independently changing the host response code.
 */
static Error_t isoParseVoucherResponse(TxnData* txn, ByteArray* buf) {
    (void)buf;
    return isoDecodeMerchantField(txn, true);
}

/*********************************************************************************************
 *                                                                                           *
 *                                      Common
 *                                                                                           *
 ********************************************************************************************/

/* Contract: Legacy inactive MAC helper retained exactly as part of the original
 * application. This diagnostic revision does not enable, certify or alter
 * verification behavior.
 */
static Error_t checkMac(const char* data, size_t len) {
    DEFINE_BYTE_ARRAY(isoMac, 128);
    DEFINE_BYTE_ARRAY(mac, LEN_MAX_ISO_MAC);
    ped()->getMac(16, data, len, mac);
    bool   isMacRetrived = false;
    size_t size          = sizeof(isoMac);
    IsoStatus_t status = iso8583()->getBin(ELEMENT_MAC_2, isoMac, &size);
    if (status == ISO_OK) {
        isMacRetrived = true;
        LOG_ISO("Parser: mac is availabe in Bit 128.");
    } else if (status == ISO_ERR_FIELD_NOT_EXIST) {
        size = sizeof(isoMac);
        if (iso8583()->getBin(ELEMENT_MAC, isoMac, &size) == ISO_OK) {
            isMacRetrived = true;
            LOG_ISO("Parser: mac is availabe in Bit 64.");
        }
    }
    if (!isMacRetrived || size != LEN_MAX_ISO_MAC) {
        LOG_ISO("%s: required verification field unavailable, rc=%d", __func__, (int)ERR_NOK);
        return ERR_NOK;
    }
    int res = memcmp(isoMac, mac, LEN_MAX_ISO_MAC);
    RETURN_VALUE_IF_NOT(res, 0, ;, ERR_NOK);
    return ERR_OK;
}

static const IsoTransaction templates[] = {
    /******************************************************************/
    /*LOG ON*/
    /******************************************************************/
    {.mti     = MTI_NET_REQ,
     .prcode  = PRC_LOG_ON,
     .builder = NULL,
     .parser  = isoParseLogOnResponse},
    /******************************************************************/
    /*Configuration*/
    /******************************************************************/
    {.mti     = MTI_AUTH_REQ,
     .prcode  = PRC_CFG,
     .builder = NULL,
     .parser  = isoParseCfgResponse},
    /******************************************************************/
    /*Settle*/
    /******************************************************************/
    {.mti     = MTI_FIN_ADVICE,
     .prcode  = PRC_SETTLE,
     .builder = NULL,
     .parser  = isoParseDefault},
    /******************************************************************/
    /*Reverse*/
    /******************************************************************/
    {.mti     = MTI_REV_ADVICE,
     .builder = NULL,
     .parser  = isoParseDefault,
     .prcode  = PRC_REVERSE},
    /******************************************************************/
    /*Purchase*/
    /******************************************************************/
    {.mti     = MTI_FIN_REQ,
     .prcode  = PRC_PURCHASE,
     .builder = NULL,
     .parser  = isoParsePurchase},
    /******************************************************************/
    /*Bill Payment*/
    /******************************************************************/
    {.mti     = MTI_FIN_REQ,
     .prcode  = PRC_BILL_PAYMENT,
     .builder = NULL,
     .parser  = isoParseDefault},
    /******************************************************************/
    /*Topup*/
    /******************************************************************/
    {.mti     = MTI_FIN_REQ,
     .prcode  = PRC_TOPUP,
     .builder = NULL,
     .parser  = isoParseDefault},
    /******************************************************************/
    /*Voucher*/
    /******************************************************************/
    {.mti     = MTI_FIN_REQ,
     .prcode  = PRC_VOUCHER,
     .builder = NULL,
     .parser  = isoParseVoucherResponse},
    /******************************************************************/
    /*Balance Inquiry*/
    /******************************************************************/
    {.mti     = MTI_AUTH_REQ,
     .prcode  = PRC_BALANCE,
     .builder = NULL,
     .parser  = isoParseBalanceResponse}};

/* Contract: Find an immutable descriptor for the requested MTI and processing-code
 * route. Return NULL when the combination is not registered.
 */
const IsoTransaction* isoFindTransaction(Mti_t mti, PrCode_t prcode) {
    for (size_t i = 0; i < ARRAY_SIZE(templates); i++) {
        if (templates[i].mti == mti && templates[i].prcode == prcode) {
            return &templates[i];
        }
    }
    return NULL;
}

