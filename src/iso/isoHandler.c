#include "isoHandler.h"
#include "sys/sys.h"
#include "settings/settings.h"
#include "ped/ped.h"
#include "utility/ltv.h"
#include "utility/utility.h"
#include "utility/arith.h"
#include "magReader/magReader.h"
#include "isoHelper.h"

/*********************************************************************************************
 *                                                                                           *
 *                                      Helpers
 *                                                                                           *
 ********************************************************************************************/

static int8_t compareMac(int keyIndex, char* data) {
    RETURN_VALUE_IF_NULL(data, ;, ERR_NULL_PARAMETER);
    uint16_t packedSize          = data[0] * 256 + data[1];
    packedSize                   = packedSize - 5; // without header
    const size_t packBufTempSize = 2048;
    if (packedSize > packBufTempSize)
        return ERR_NOK;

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
        return ERR_NOK;
    }
    LOG_ISO("[mac (%d)] [%s]", length, mac);
    // pedGetMacAscii(keyIndex, 16, packBufTemp, packedSize - 8, (char
    // *)asciiMac);
    MEM_FREE(packBufTemp);
    int8_t macCompare = memcmp(mac, asciiMac, 8);
    if (macCompare != 0) {
        LOG_ISO("mac:::::::::check mac failed !!!!");
        return ERR_NOK;
    }
    LOG_ISO("mac:::::::::check mac succeed !!!!");
    return ERR_OK;
}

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
    return result;
}

static void decodeBalanceValue(char* str, char* out, size_t len) {
    int  index          = 0;
    char accountType[3] = {0};
    char balanceType[3] = {0};
    char currency[5]    = {0};
    char debitType[2]   = {0};
    char balance[13]    = {0};

    LOG_ISO("decodeBalanceValue::str[%s]", str);

    memcpy(accountType, str + index, 2);
    index += 2;
    memcpy(balanceType, str + index, 2);
    index += 2;
    memcpy(currency, str + index, 3);
    index += 3;
    memcpy(debitType, str + index, 1);
    index += 1;
    memcpy(balance, str + index, 12);
    index += 12;
    memset(out, 0, len);
    removeLeadingZeros(balance, out, len);
}

static Error_t checkIinData(void) {
    DEFINE_STRING(feild, 128);
    IsoStatus_t status = iso8583()->getStr(ELEMENT_ACQUIRING_INSTITUTION_ID,
                                          feild, sizeof(feild));
    /* Preserve prior optional-IIN behavior when the field is absent. */
    if (status == ISO_ERR_FIELD_NOT_EXIST)
        return ERR_OK;
    if (status != ISO_OK)
        return ERR_NOK;
    size_t len = strlen(feild);
    if (len >= sizeof(settings()->terminal.acquirerIIN))
        return ERR_NOK;
    memset(settings()->terminal.acquirerIIN, 0,
           sizeof(settings()->terminal.acquirerIIN));
    memcpy(settings()->terminal.acquirerIIN, feild, len + 1u);
    return ERR_OK;
}

/* Merchant description is optional. Only call the decoder for an actual,
   successfully retrieved value; pass its content length, not capacity. */
static Error_t readMerchantDesc(TxnData* txn, char* buffer, size_t capacity) {
    IsoStatus_t status = iso8583()->getStr(ELEMENT_ADDITIONAL_DATA_PRIVATE,
                                          buffer, capacity);
    if (status == ISO_ERR_FIELD_NOT_EXIST)
        return ERR_OK;
    if (status != ISO_OK)
        return ERR_NOK;
    if (buffer[0] != 0)
        decodeMerchantDesc(buffer, strlen(buffer), txn);
    return ERR_OK;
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
static bool extractKahrobaPan(const char* field116, size_t fieldLen, char* pan,
                              size_t panSize) {
    if (!field116 || !pan)
        return false;

    if (fieldLen < KAHROBA_F116_HEADER_LEN)
        return false;

    size_t panLen = fieldLen - KAHROBA_F116_HEADER_LEN;

    if (panLen < LEN_MIN_PAN || panLen > LEN_MAX_PAN || panSize <= panLen)
        return false;

    const char* source = field116 + KAHROBA_F116_HEADER_LEN;

    for (size_t i = 0; i < panLen; ++i) {
        char c = source[i];

        if ((c < '0' || c > '9') && c != '*')
            return false;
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

static Error_t isoParseLogOnResponse(TxnData* txn, ByteArray* buf) {
    /*
     MASTER		917862ab54de7c916091b5c9a7de0189
     PIN		d15d58bb29135b15f56025b2accc027f
     MAC		f876114e0cf7c40dbeaf75b785accf0c
     DATA		498de4bc8b32a43369ebdbaab20b8e0b
    */
#if defined CHECK_LOGON_MAC
    result = compareMac(&isoMsg, packBufTemp, TAK_INDEX, packedSize);
    if (result != SDK_OK)
        return result;
#endif
    const size_t feildSize = 1028;
    char*        feild     = MEM_ALLOC(feildSize);
    RETURN_VALUE_IF_NULL(feild, ;, ERR_NOK);
    memset(feild, 0, feildSize);
    if (readMerchantDesc(txn, feild, feildSize) != ERR_OK) {
        MEM_FREE(feild);
        return ERR_NOK;
    }
    memset(feild, 0, feildSize);
    if (iso8583()->getStr(ELEMENT_TERMINAL_ID, feild, feildSize) != ISO_OK ||
        strlen(feild) >= sizeof(settings()->terminal.terminalId)) {
        MEM_FREE(feild);
        return ERR_NOK;
    }
    size_t terminalNumSize = sizeof(settings()->terminal.terminalId);
    memset(settings()->terminal.terminalId, 0, terminalNumSize);
    memcpy(settings()->terminal.terminalId, feild, strlen(feild) + 1u);
    LOG_DEBUG("terminal number = %s", feild);
    MEM_FREE(feild);
    RETURN_VALUE_IF_NOT(setWorkingKeys(), ERR_OK, ;, ERR_NOK);
    return ERR_OK;
}

static Error_t isoParseCfgResponse(TxnData* txn, ByteArray* buf) {
    /*
     MASTER		917862ab54de7c916091b5c9a7de0189
     PIN		d15d58bb29135b15f56025b2accc027f
     MAC		f876114e0cf7c40dbeaf75b785accf0c
     DATA		498de4bc8b32a43369ebdbaab20b8e0b
    */
#if defined CHECK_LOGON_MAC
    result = compareMac(&isoMsg, packBufTemp, TAK_INDEX, packedSize);
    if (result != SDK_OK)
        return result;
#endif
    const size_t feildSize = 1028;
    char*        feild     = MEM_ALLOC(feildSize);
    RETURN_VALUE_IF_NULL(feild, ;, ERR_NOK);
    memset(feild, 0, feildSize);
    if (checkIinData() != ERR_OK) {
        MEM_FREE(feild);
        return ERR_NOK;
    }
    memset(feild, 0, feildSize);
    if (iso8583()->getStr(ELEMENT_CARD_ACCEPTOR_ID, feild, feildSize) != ISO_OK ||
        strlen(feild) >= sizeof(settings()->terminal.merchantId)) {
        MEM_FREE(feild);
        return ERR_NOK;
    }
    RESET_STRING(settings()->terminal.merchantId);
    memcpy(settings()->terminal.merchantId, feild, strlen(feild) + 1u);
    LOG_ISO("Merchant Id = %s", settings()->terminal.merchantId);
    memset(feild, 0, feildSize);
    if (readMerchantDesc(txn, feild, feildSize) != ERR_OK) {
        MEM_FREE(feild);
        return ERR_NOK;
    }
    // compareMac(TAK_INDEX, buf);
    MEM_FREE(feild);
    settings()->terminal.isCfgDone = true;
    return ERR_OK;
}

static Error_t isoParseDefault(TxnData* txn, ByteArray* buf) { return ERR_OK; }

static Error_t isoParsePurchase(TxnData* txn, ByteArray* buf) {
    if (txn->core.txnType == TXN_KAHROBA_PURCHASE) {
        DEFINE_STRING(feild, 128);
        IsoStatus_t status = iso8583()->getStr(
            ELEMENT_RESERVED_NATIONAL_116, feild, sizeof(feild));
        if (status == ISO_OK) {
            if (!extractKahrobaPan(feild, strlen(feild), txn->core.pan,
                                   sizeof(txn->core.pan)))
                return ERR_NOK;
            LOG_ISO("Parser: Kahroba extracted pan = %s", txn->core.pan);
            return ERR_OK;
        }
        LOG_ISO("Parser: failed to extracted pan for kahroba purchase");
        if (status != ISO_ERR_FIELD_NOT_EXIST)
            return ERR_NOK;
    }
    return ERR_OK;
}

static Error_t isoParseBillResponse(TxnData* txn, ByteArray* buf) {}

static Error_t isoParseBalanceResponse(TxnData* txn, ByteArray* buf) {
    const size_t feildSize = 1028;
    char*        feild     = MEM_ALLOC(feildSize);
    RETURN_VALUE_IF_NULL(feild, ;, ERR_NOK);
    memset(feild, 0, feildSize);
    if (readMerchantDesc(txn, feild, feildSize) != ERR_OK) {
        MEM_FREE(feild);
        return ERR_NOK;
    }
    memset(feild, 0, feildSize);
    DEFINE_STRING(available, 16);
    DEFINE_STRING(ledger, 16);
    IsoStatus_t amountStatus =
        iso8583()->getStr(ELEMENT_ADDITIONAL_AMOUNTS, feild, feildSize);
    if (amountStatus == ISO_OK) {
        /* Both decoded entries need their complete source text. */
        if (strlen(feild) < 40u) {
            MEM_FREE(feild);
            return ERR_NOK;
        }
        decodeBalanceValue(feild, available, sizeof(available));
        decodeBalanceValue(feild + 20, ledger, sizeof(ledger));
        LOG_ISO("Parser: balance txn amount is in Bit 54. available = %s, "
                "ledger = %s",
                available, ledger);
    } else if (amountStatus == ISO_ERR_FIELD_NOT_EXIST &&
               iso8583()->getStr(ELEMENT_AMOUNT_TRANSACTION, feild,
                                  feildSize) == ISO_OK) {
        removeLeadingZeros(feild, available, sizeof(available));
        LOG_ISO("Parser: balance txn amount is in Bit 4. available = %s",
                available);
    } else {
        MEM_FREE(feild);
        return ERR_NOK;
    }
    MEM_FREE(feild);

    if (txn->core.txnType == TXN_KAHROBA_BALANCE) {
        DEFINE_STRING(feild, 128);
        IsoStatus_t status = iso8583()->getStr(ELEMENT_PAN, feild,
                                               sizeof(feild));
        if (status == ISO_OK) {
            size_t len = strlen(feild);
            if (len >= sizeof(txn->core.pan))
                return ERR_NOK;
            memset(txn->core.pan, 0, sizeof(txn->core.pan));
            memcpy(txn->core.pan, feild, len + 1u);
            LOG_ISO("Parser: Kahroba extracted pan = %s", txn->core.pan);
        } else {
            LOG_ISO("Parser: failed to extracted pan for kahroba purchase");
            if (status != ISO_ERR_FIELD_NOT_EXIST)
                return ERR_NOK;
        }
    }

    str2u64(available, &txn->extention.balance.available);
    str2u64(ledger, &txn->extention.balance.ledger);
    return ERR_OK;
}

static Error_t isoParsePayResponse(TxnData* txn, ByteArray* buf) {}

static Error_t isoParseVoucherResponse(TxnData* txn, ByteArray* buf) {
    const size_t feildSize = 1028;
    char*        feild     = MEM_ALLOC(feildSize);
    RETURN_VALUE_IF_NULL(feild, ;, ERR_NOK);
    memset(feild, 0, feildSize);
    if (readMerchantDesc(txn, feild, feildSize) != ERR_OK) {
        MEM_FREE(feild);
        return ERR_NOK;
    }
    MEM_FREE(feild);
    return ERR_OK;
}

/*********************************************************************************************
 *                                                                                           *
 *                                      Common
 *                                                                                           *
 ********************************************************************************************/

static Error_t isoPack(ByteArray* buf) {
    size_t capacity, packedLen = 0;
    IsoHeaderData_t hd;
    IsoStatus_t ret;

    if (!buf)
        return ERR_NOK;
    buf->len = 0;
    if (!buf->data)
        return ERR_NOK;
    capacity = (size_t)buf->capacity;
    if ((uint32_t)capacity != buf->capacity)
        return ERR_NOK;

    hd = (IsoHeaderData_t){.nii = settings()->server.mainServerNii};
    ret = iso8583()->packFrame(buf->data, capacity, &packedLen, &hd);
    RETURN_VALUE_IF_NOT(ret, ISO_OK, ;, ERR_NOK);

    /* packFrame guarantees packedLen <= capacity; ByteArray capacity
       is uint32_t, so the length fits without narrowing loss. */
    buf->len = (uint32_t)packedLen;
    return ERR_OK;
}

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
    if (!isMacRetrived || size != LEN_MAX_ISO_MAC)
        return ERR_NOK;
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
     .parser  = isoParseBillResponse},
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

const IsoTransaction* isoFindTransaction(Mti_t mti, PrCode_t prcode) {
    for (size_t i = 0; i < ARRAY_SIZE(templates); i++) {
        if (templates[i].mti == mti && templates[i].prcode == prcode) {
            return &templates[i];
        }
    }
    return NULL;
}

Error_t isoBuild(Mti_t mti, PrCode_t prcode, uint8_t* fields,
                 uint16_t fieldsCnt, TxnData* txn, ByteArray* buf,
                 void* userData) {
    if (buf)
        buf->len = 0;
    if (!txn || !buf || !buf->data ||
        buf->capacity <= ISO_FRAME_HEADER_SIZE ||
        (uint32_t)(size_t)buf->capacity != buf->capacity ||
        (fieldsCnt > 0u && !fields)) {
        LOG_ISO("ISO Builder: invalid arguments");
        return ERR_NOK;
    }

    if (txn->core.txnType == TXN_KAHROBA_PURCHASE && !userData) {
        LOG_ISO("ISO Builder: Kahroba context missing");
        return ERR_NOK;
    }

    LOG_ISO("ISO Builder: MTI=%u PRCode=%u fieldCount=%u", (unsigned)mti,
            (unsigned)prcode, (unsigned)fieldsCnt);

    IsoTransaction* itxn = isoFindTransaction(mti, prcode);
    if (!itxn)
        return ERR_NOK;

    iso8583()->reset();
    if (setMti(mti) != ERR_OK)
        return ERR_NOK;

    for (size_t i = 0u; i < fieldsCnt; ++i) {
        bool found = false;

        for (size_t j = 0u; j < ARRAY_SIZE(isoHelper); ++j) {
            if (isoHelper[j].feild != fields[i])
                continue;

            found = true;

            if (!isoHelper[j].set) {
                LOG_ISO("ISO Builder: setter unavailable field=%u",
                        (unsigned)fields[i]);
                iso8583()->reset();
                return ERR_NOK;
            }

            int8_t rc = isoHelper[j].set(txn, userData);

            if (rc != ERR_OK) {
                LOG_ERROR("ISO Builder: field=%u failed, rc=%d",
                          (unsigned)fields[i], (int)rc);
                iso8583()->reset();
                return ERR_NOK;
            }

            break;
        }

        if (!found) {
            LOG_ISO("ISO Builder: unsupported field=%u", (unsigned)fields[i]);
            iso8583()->reset();
            return ERR_NOK;
        }
    }

    if (itxn->builder) {
        if (itxn->builder(txn, buf) != ERR_OK) {
            buf->len = 0;
            return ERR_NOK;
        }
    }

    Error_t rc = isoPack(buf);

    LOG_ISO("ISO Builder: pack result=%d length=%lu", (int)rc,
            (unsigned long)buf->len);

    return rc;
}

RespCode_t isoParse(Mti_t mti, PrCode_t prcode, TxnData* txn, ByteArray* buf) {
    RETURN_VALUE_IF_NULL(buf, ;, ERR_NULL_PARAMETER);
    RETURN_VALUE_IF_NULL(txn, ;, ERR_NULL_PARAMETER);
    /* The receive length must describe accessible ByteArray storage. */
    if (!buf->data || buf->len > buf->capacity ||
        (uint32_t)(size_t)buf->len != buf->len) {
        iso8583()->reset();
        return ERR_NOK;
    }
    IsoStatus_t st = iso8583()->parse(buf->data, (size_t)buf->len);
    RETURN_VALUE_IF_NOT(st, ISO_OK, ;, ERR_NOK);

    // Check mac
    // uint16_t packedSize = buf->data[0] * 256 + buf->data[1];
    // packedSize          = packedSize - 5; // without header
    // Error_t res         = checkMac(buf->data + 7, packedSize -
    // LEN_MAX_ISO_MAC);
    // RETURN_VALUE_IF_NOT(res, ERR_OK, ;, ERR_NOK);

    DEFINE_STRING(feild, 128);
    if (iso8583()->getStr(ELEMENT_RESPONSE_CODE, feild, sizeof(feild)) != ISO_OK ||
        strlen(feild) != 2u ||
        feild[0] < '0' || feild[0] > '9' ||
        feild[1] < '0' || feild[1] > '9')
        return ERR_NOK;
    RespCode_t respCode = (RespCode_t)((feild[0] - '0') * 10 +
                                       (feild[1] - '0'));
    txn->core.respCode = respCode;
    LOG_ISO("Parser: txn responce code = %d", respCode);
    RESET_STRING(feild);
    txn->core.rrn = txn->core.trace = 0;
    if (iso8583()->getStr(ELEMENT_RETRIEVAL_REFERENCE_NUMBER, feild, sizeof(feild)) ==
        ISO_OK) {
        if (!STRING_TO_U64(feild, &txn->core.rrn)) {
            LOG_ERROR("Iso Parser: error in converting rrn to llu");
        }
    }
    RESET_STRING(feild);
    if (iso8583()->getStr(ELEMENT_AUTH_ID_RESPONSE, feild, sizeof(feild)) == ISO_OK) {
        STRING_TO_U32(feild, &txn->core.trace);
    }
    LOG_ISO("Iso Parser: txn rrn = %llu", txn->core.rrn);
    LOG_ISO("Iso Parser: txn trace = %lu", txn->core.trace);
    RETURN_VALUE_IF_NOT(respCode, RESP_CODE_SUCESS, ;, respCode);
    // for (int i = 0; i < iso8583()->handler.fieldItems; i++) {
    //     if (iso8583()->msg.field[i].ptr != NULL) {
    //         for (size_t j = 0; j < sizeof(isoHelper); j++) {
    //             if (isoHelper[j].feild == i) {
    //                 if (isoHelper[j].get) {
    //                     isoHelper[j].get(txn);
    //                 }
    //                 break;
    //             }
    //         }
    //     }
    // }
    IsoTransaction* itxn = isoFindTransaction(mti, prcode);
    RETURN_VALUE_IF_NULL(itxn, ;, ERR_NOK);
    RETURN_VALUE_IF_NOT(itxn->parser(txn, buf), ERR_OK, ;, ERR_NOK);
    return respCode;
}