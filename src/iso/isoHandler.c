#include "isoHandler.h"
#include "sys/sys.h"
#include "settings/settings.h"
#include "ped/ped.h"
#include "utility/ltv.h"
#include "utility/utility.h"
#include "utility/arith.h"
#include "magReader/magReader.h"
#include "isoHelper.h"
#include "isoMac.h"

/*********************************************************************************************
 *                                                                                           *
 *                                      Helpers
 *                                                                                           *
 ********************************************************************************************/

static IsoStatus_t readNumericField(uint16_t field, size_t expectedLen,
                                    uint64_t* value) {

    uint8_t     buffer[12];
    size_t      len;
    size_t      i;
    uint64_t    number;
    IsoStatus_t ret;

    if (!value || expectedLen == 0u || expectedLen > sizeof(buffer)) {

        return ISO_ERR_INPUT;
    }

    len = sizeof(buffer);

    ret = iso8583()->getBin(field, buffer, &len);

    if (ret != ISO_OK)
        return ret;

    if (len != expectedLen) {
        LOG_ISO("ISO[RESP] field=%u invalid length=%u", (unsigned)field,
                (unsigned)len);

        return ISO_ERR_LENGTH_MISMATCH;
    }

    number = 0u;

    for (i = 0u; i < len; ++i) {

        if (buffer[i] < '0' || buffer[i] > '9') {

            LOG_ISO("ISO[RESP] field=%u non-numeric", (unsigned)field);

            return ISO_ERR_INVALID_FORMAT;
        }

        number = number * 10u + (uint64_t)(buffer[i] - '0');
    }

    *value = number;

    return ISO_OK;
}

static Error_t validateResponseMti(Mti_t requestMti) {

    const char* mti;
    unsigned    responseMti;
    unsigned    expectedMti;
    size_t      i;

    mti = iso8583()->getMTI();

    if (!mti || strlen(mti) != 4u) {
        LOG_ISO("ISO[RESP] invalid MTI");
        return ERR_NOK;
    }

    responseMti = 0u;

    for (i = 0u; i < 4u; ++i) {

        if (mti[i] < '0' || mti[i] > '9')
            return ERR_NOK;

        responseMti = responseMti * 10u + (unsigned)(mti[i] - '0');
    }

    expectedMti = (unsigned)requestMti + 10u;

    if (responseMti != expectedMti) {

        LOG_ISO("ISO[RESP] MTI mismatch: "
                "expected=%04u received=%04u",
                expectedMti, responseMti);

        return ERR_NOK;
    }

    LOG_ISO("ISO[RESP] MTI=%04u validated", responseMti);

    return ERR_OK;
}

static Error_t validateResponseFields(const TxnData* txn) {

    uint64_t    value;
    IsoStatus_t ret;

    /*
     * Field 11: STAN
     */
    ret = readNumericField(ELEMENT_STAN, 6u, &value);

    if (ret == ISO_OK) {

        if (value != txn->core.stan) {

            LOG_ISO("ISO[RESP] STAN mismatch: "
                    "expected=%lu received=%lu",
                    (unsigned long)txn->core.stan, (unsigned long)value);

            return ERR_NOK;
        }

        LOG_ISO("ISO[RESP] STAN validated");

    } else if (ret == ISO_ERR_FIELD_NOT_EXIST) {

        LOG_ISO("ISO[RESP] STAN not present");

    } else {

        LOG_ISO("ISO[RESP] invalid STAN rc=%d", (int)ret);

        return ERR_NOK;
    }

    /*
     * Field 3: Processing code
     */
    ret = readNumericField(ELEMENT_PROCESSING_CODE, 6u, &value);

    if (ret == ISO_OK) {

        if (value != txn->core.processCode) {

            LOG_ISO("ISO[RESP] processing code mismatch: "
                    "expected=%lu received=%lu",
                    (unsigned long)txn->core.processCode, (unsigned long)value);

            return ERR_NOK;
        }

        LOG_ISO("ISO[RESP] processing code validated");

    } else if (ret == ISO_ERR_FIELD_NOT_EXIST) {

        LOG_ISO("ISO[RESP] processing code not present");

    } else {

        LOG_ISO("ISO[RESP] invalid processing code rc=%d", (int)ret);

        return ERR_NOK;
    }

    return ERR_OK;
}

static void getMacPolicy(Mti_t mti, PrCode_t prcode, IsoMacPolicy* policy) {

    /*
     * Default policy for existing transactions.
     */
    policy->txRole   = PED_KEY_ROLE_MAC;
    policy->rxRole   = PED_KEY_ROLE_MAC;
    policy->rxPolicy = ISO_MAC_RX_IF_PRESENT;

    /*
     * RKI1: bootstrap authentication key.
     */
    if (mti == MTI_NET_REQ && prcode == PRC_MASTER_KEY_INJECTION) {

        policy->txRole = PED_KEY_ROLE_RKI_SHARED_MAC;

        policy->rxRole = PED_KEY_ROLE_RKI_SHARED_MAC;

        policy->rxPolicy = ISO_MAC_RX_REQUIRED;

        return;
    }

    /*
     * RKI2 and RKI3: derived authentication key.
     */
    if ((mti == MTI_NET_ADVICE && prcode == PRC_MASTER_KEY_INJECTION) ||

        (mti == MTI_NET_REQ && prcode == PRC_WORKING_KEY_EXCHANGE)) {

        policy->txRole = PED_KEY_ROLE_RKI_NMPK;
        policy->rxRole = PED_KEY_ROLE_RKI_NMPK;

        policy->rxPolicy = ISO_MAC_RX_REQUIRED;

        return;
    }

    /*
     * Preserve current normal logon compatibility
     * until its key-selection rules are confirmed.
     */
    if (mti == MTI_NET_REQ && prcode == PRC_LOG_ON) {

        policy->rxPolicy = ISO_MAC_RX_DISABLED;
    }
}

/* Response MAC verification is pending Step 4C. */

static Error_t setWorkingKeys(void) {
    const size_t      keysSize = 512u;
    uint8_t*          keys;
    volatile uint8_t* wipe;
    size_t            size = keysSize;
    size_t            i;
    Error_t           result = ERR_NOK;
    IsoStatus_t       ret;
    PedErr_t          pedErr;

    keys = MEM_ALLOC(keysSize);
    if (!keys) {
        LOG_ISO("ISO[KEY] allocation failed");
        return ERR_NOK;
    }
    ret = iso8583()->getBin(ELEMENT_RESERVED_PRIVATE_62, keys, &size);
    if (ret != ISO_OK || size < 48u) {
        LOG_ISO("ISO[KEY] invalid field 62 rc=%d len=%lu", (int)ret,
                (unsigned long)size);
        goto cleanup;
    }
    /* Preserve legacy normal logon order and allow any existing trailing data.
     */
    LOG_ISO("ISO[KEY] working key import begin len=%lu", (unsigned long)size);
    pedErr = ped()->injectPinKey(keys, 16u);
    LOG_ISO("ISO[KEY] PIN import rc=%d", (int)pedErr);
    if (pedErr != PED_ERR_OK)
        goto cleanup;
    pedErr = ped()->injectMacKey(keys + 16u, 16u);
    LOG_ISO("ISO[KEY] MAC import rc=%d", (int)pedErr);
    if (pedErr != PED_ERR_OK)
        goto cleanup;
    pedErr = ped()->injectDataKey(keys + 32u, 16u);
    LOG_ISO("ISO[KEY] DATA import rc=%d", (int)pedErr);
    if (pedErr != PED_ERR_OK)
        goto cleanup;
    result = ERR_OK;
cleanup:
    wipe = keys;
    for (i = 0u; i < keysSize; ++i)
        wipe[i] = 0u;
    MEM_FREE(keys);
    LOG_ISO("ISO[KEY] import result=%d", (int)result);
    return result;
}

static void decodeBalanceValue(char* str, char* out, size_t len) {
    int  index          = 0;
    char accountType[3] = {0};
    char balanceType[3] = {0};
    char currency[5]    = {0};
    char debitType[2]   = {0};
    char balance[13]    = {0};

    LOG_ISO("ISO[RESP] decode balance record");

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

static Error_t checkIinData() {
    DEFINE_BYTE_ARRAY(feild, 128);
    size_t      size = sizeof(feild);
    IsoStatus_t ret =
        iso8583()->getBin(ELEMENT_ACQUIRING_INSTITUTION_ID, feild, &size);
    RETURN_VALUE_IF_NOT(ret, ISO_OK, ;, ERR_NOK);
    if (size >= sizeof(settings()->terminal.acquirerIIN)) {
        LOG_ISO("ISO[RESP] field 32 exceeds destination capacity");
        return ERR_NOK;
    }
    memset(settings()->terminal.acquirerIIN, 0,
           sizeof(settings()->terminal.acquirerIIN));
    memcpy(settings()->terminal.acquirerIIN, feild, size);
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

static Error_t isoParseLogOnResponse(TxnData* txn, ByteArray* buf,
                                     void* userData) {
    (void)userData;
    const size_t feildSize = 1028;
    char*        feild     = MEM_ALLOC(feildSize);
    RETURN_VALUE_IF_NULL(feild, ;, ERR_NOK);
    memset(feild, 0, feildSize);
    if (iso8583()->getStr(ELEMENT_ADDITIONAL_DATA_PRIVATE, feild, feildSize) ==
        ISO_OK)
        decodeMerchantDesc(feild, txn);
    memset(feild, 0, feildSize);
    if (iso8583()->getStr(ELEMENT_TERMINAL_ID, feild, feildSize) == ISO_OK) {
        size_t terminalNumSize = sizeof(settings()->terminal.terminalId);
        if (strlen(feild) >= terminalNumSize) {
            LOG_ISO("ISO[RESP] terminal ID too long");
            MEM_FREE(feild);
            return ERR_NOK;
        }
        memset(settings()->terminal.terminalId, 0, terminalNumSize);
        memcpy(settings()->terminal.terminalId, feild, strlen(feild));
        LOG_ISO("ISO[RESP] terminal ID processed");
    } else {
        LOG_ISO("ISO[RESP] terminal ID not updated");
    }
    MEM_FREE(feild);
    RETURN_VALUE_IF_NOT(setWorkingKeys(), ERR_OK, ;, ERR_NOK);
    return ERR_OK;
}

static Error_t isoParseCfgResponse(TxnData* txn, ByteArray* buf,
                                   void* userData) {
    (void)userData;
    const size_t feildSize = 1028;
    char*        feild     = MEM_ALLOC(feildSize);
    RETURN_VALUE_IF_NULL(feild, ;, ERR_NOK);
    memset(feild, 0, feildSize);
    if (checkIinData() != ERR_OK)
        LOG_ISO("ISO[RESP] field 32 not updated");
    memset(feild, 0, feildSize);
    if (iso8583()->getStr(ELEMENT_CARD_ACCEPTOR_ID, feild, feildSize) ==
        ISO_OK) {
        if (strlen(feild) >= sizeof(settings()->terminal.merchantId)) {
            LOG_ISO("ISO[RESP] merchant ID too long");
            MEM_FREE(feild);
            return ERR_NOK;
        }
        RESET_STRING(settings()->terminal.merchantId);
        memcpy(settings()->terminal.merchantId, feild, strlen(feild));
        LOG_ISO("ISO[RESP] merchant ID processed");
    } else {
        LOG_ISO("ISO[RESP] merchant ID not updated");
    }
    memset(feild, 0, feildSize);
    if (iso8583()->getStr(ELEMENT_ADDITIONAL_DATA_PRIVATE, feild, feildSize) ==
        ISO_OK)
        decodeMerchantDesc(feild, txn);
    MEM_FREE(feild);
    settings()->terminal.isCfgDone = true;
    return ERR_OK;
}

static Error_t isoParseDefault(TxnData* txn, ByteArray* buf, void* userData) {
    (void)txn;
    (void)buf;
    (void)userData;
    return ERR_OK;
}

static Error_t isoParsePurchase(TxnData* txn, ByteArray* buf, void* userData) {
    (void)userData;
    if (txn->core.txnType == TXN_KAHROBA_PURCHASE) {
        DEFINE_STRING(feild, 128);
        if (iso8583()->getStr(ELEMENT_RESERVED_NATIONAL_116, feild,
                              sizeof(feild)) == ISO_OK) {
            if (!extractKahrobaPan(feild, strlen(feild), txn->core.pan,
                                   sizeof(txn->core.pan))) {
                LOG_ISO("ISO[RESP] invalid Kahroba field 116 PAN");
                return ERR_NOK;
            }
            LOG_ISO("ISO[RESP] Kahroba PAN extracted");
            return ERR_OK;
        }
        LOG_ISO("ISO[RESP] Kahroba PAN field unavailable");
    }
    return ERR_OK;
}

static Error_t isoParseBillResponse(TxnData* txn, ByteArray* buf,
                                    void* userData) {
    (void)txn;
    (void)buf;
    (void)userData;
    LOG_ISO("ISO[RESP] bill response parser has no additional fields");
    return ERR_OK;
}

static Error_t isoParseBalanceResponse(TxnData* txn, ByteArray* buf,
                                       void* userData) {
    (void)userData;
    const size_t feildSize = 1028;
    char*        feild     = MEM_ALLOC(feildSize);
    RETURN_VALUE_IF_NULL(feild, ;, ERR_NOK);
    memset(feild, 0, feildSize);
    if (iso8583()->getStr(ELEMENT_ADDITIONAL_DATA_PRIVATE, feild, feildSize) ==
        ISO_OK)
        decodeMerchantDesc(feild, txn);
    memset(feild, 0, feildSize);
    DEFINE_STRING(available, 16);
    DEFINE_STRING(ledger, 16);
    if (iso8583()->getStr(ELEMENT_ADDITIONAL_AMOUNTS, feild, feildSize) ==
        ISO_OK) {
        if (strlen(feild) < 40u) {
            LOG_ISO("ISO[RESP] field 54 too short for two balance records");
            MEM_FREE(feild);
            return ERR_NOK;
        }
        decodeBalanceValue(feild, available, sizeof(available));
        decodeBalanceValue(feild + 20, ledger, sizeof(ledger));
        LOG_ISO("ISO[RESP] balances extracted from field 54");
    } else if (iso8583()->getStr(ELEMENT_AMOUNT_TRANSACTION, feild,
                                 feildSize) == ISO_OK) {
        removeLeadingZeros(feild, available, sizeof(available));
        LOG_ISO("ISO[RESP] balance extracted from field 4");
    }
    MEM_FREE(feild);

    if (txn->core.txnType == TXN_KAHROBA_BALANCE) {
        DEFINE_STRING(feild, 128);
        if (iso8583()->getStr(ELEMENT_PAN, feild, sizeof(feild)) == ISO_OK) {
            if (strlen(feild) >= sizeof(txn->core.pan)) {
                LOG_ISO("ISO[RESP] Kahroba PAN too long");
                return ERR_NOK;
            }
            memset(txn->core.pan, 0, sizeof(txn->core.pan));
            memcpy(txn->core.pan, feild, strlen(feild));
            LOG_ISO("ISO[RESP] Kahroba PAN extracted");
        } else {
            LOG_ISO("ISO[RESP] Kahroba balance PAN unavailable");
        }
    }

    str2u64(available, &txn->extention.balance.available);
    str2u64(ledger, &txn->extention.balance.ledger);
    return ERR_OK;
}

/* Unused empty isoParsePayResponse removed. */

static Error_t isoParseVoucherResponse(TxnData* txn, ByteArray* buf,
                                       void* userData) {
    (void)userData;
    const size_t feildSize = 1028;
    char*        feild     = MEM_ALLOC(feildSize);
    RETURN_VALUE_IF_NULL(feild, ;, ERR_NOK);
    memset(feild, 0, feildSize);
    if (iso8583()->getStr(ELEMENT_ADDITIONAL_DATA_PRIVATE, feild, feildSize) ==
        ISO_OK)
        decodeMerchantDesc(feild, txn);
    MEM_FREE(feild);
    return ERR_OK;
}

/*********************************************************************************************
 *                                                                                           *
 *                                      Common
 *                                                                                           *
 ********************************************************************************************/

static Error_t isoPack(ByteArray* buf) {
    uint8_t*          tmpBuf;
    volatile uint8_t* wipe;
    size_t            i;
    size_t            packedLen = 0u;
    IsoHeaderData_t   hd;
    IsoStatus_t       ret;
    Error_t           result = ERR_NOK;

    if (!buf || !buf->data) {
        LOG_ISO("ISO[PACK] invalid ByteArray");
        return ERR_NOK;
    }
    buf->len = 0u;
    tmpBuf   = MEM_ALLOC(ISO_MAX_BUFFER);
    if (!tmpBuf) {
        LOG_ISO("ISO[PACK] allocation failed");
        return ERR_NOK;
    }
    memset(tmpBuf, 0, ISO_MAX_BUFFER);
    ret = iso8583()->pack(tmpBuf, &packedLen);
    if (ret != ISO_OK || packedLen > ISO_MAX_BUFFER) {
        LOG_ISO("ISO[PACK] payload pack failed rc=%d len=%lu", (int)ret,
                (unsigned long)packedLen);
        goto cleanup;
    }
    /* The existing pack/addHeader APIs cannot enforce destination capacity. */
    memset(&hd, 0, sizeof(hd));
    hd.nii = settings()->server.mainServerNii;
    ret =
        iso8583()->addHeader(buf->data, buf->capacity, tmpBuf, &packedLen, &hd);
    if (ret != ISO_OK) {
        LOG_ISO("ISO[FRAME] addHeader failed rc=%d", (int)ret);
        goto cleanup;
    }
    buf->len = packedLen;
    result   = ERR_OK;
cleanup:
    wipe = tmpBuf;
    for (i = 0u; i < ISO_MAX_BUFFER; ++i)
        wipe[i] = 0u;
    MEM_FREE(tmpBuf);
    return result;
}

/* Do not enable the old binary-vs-ASCII MAC comparison. */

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
        buf->len = 0u;
    if (!txn || !buf || !buf->data || (fieldsCnt > 0u && !fields)) {
        LOG_ISO("ISO[BUILD] invalid arguments");
        return ERR_NOK;
    }

    if (txn->core.txnType == TXN_KAHROBA_PURCHASE && !userData) {
        LOG_ISO("ISO[BUILD] Kahroba context missing");
        return ERR_NOK;
    }

    LOG_ISO("ISO[BUILD] MTI=%04u prcode=%06lu fieldCount=%u", (unsigned)mti,
            (unsigned long)prcode, (unsigned)fieldsCnt);

    const IsoTransaction* itxn = isoFindTransaction(mti, prcode);
    if (!itxn) {
        LOG_ISO("ISO[BUILD] no matching transaction template");
        return ERR_NOK;
    }

    uint16_t     macField = 0u;
    IsoMacPolicy macPolicy;

    iso8583()->reset();

    if (setMti(mti) != ERR_OK) {
        LOG_ISO("ISO[BUILD] MTI setter failed");
        return ERR_NOK;
    }

    for (size_t i = 0u; i < fieldsCnt; ++i) {

        /*
         * Defer MAC generation until every other
         * field and custom builder has completed.
         */
        if (fields[i] == ELEMENT_MAC || fields[i] == ELEMENT_MAC_2) {

            if (macField != 0u) {

                LOG_ISO("ISO[BUILD] duplicate MAC field");

                iso8583()->reset();

                return ERR_NOK;
            }

            macField = fields[i];

            continue;
        }

        bool found = false;

        for (size_t j = 0u; j < ARRAY_SIZE(isoHelper); ++j) {
            if (isoHelper[j].feild != fields[i])
                continue;

            found = true;

            if (!isoHelper[j].set) {
                LOG_ISO("ISO[BUILD] setter unavailable field=%u",
                        (unsigned)fields[i]);
                iso8583()->reset();
                return ERR_NOK;
            }

            int8_t rc = isoHelper[j].set(txn, userData);

            if (rc != ERR_OK) {
                LOG_ISO("ISO[BUILD] field=%u failed rc=%d", (unsigned)fields[i],
                        (int)rc);
                iso8583()->reset();
                return ERR_NOK;
            }

            break;
        }

        if (!found) {
            LOG_ISO("ISO[BUILD] unsupported field=%u", (unsigned)fields[i]);
            iso8583()->reset();
            return ERR_NOK;
        }
    }

    if (itxn->builder) {
        if (itxn->builder(txn, buf, userData) != ERR_OK) {
            LOG_ISO("ISO[BUILD] transaction builder failed");
            iso8583()->reset();
            return ERR_NOK;
        }
    }

    getMacPolicy(mti, prcode, &macPolicy);

    /*
     * All currently configured transactions require
     * an outgoing MAC.
     */
    if (macField == 0u) {

        LOG_ISO("ISO[BUILD] MAC field not configured");

        iso8583()->reset();

        return ERR_NOK;
    }

    if (isoMacPrepare(macField) != ERR_OK) {

        iso8583()->reset();

        return ERR_NOK;
    }

    /*
     * Serialize the complete message only once.
     */
    Error_t rc = isoPack(buf);

    if (rc == ERR_OK) {

        rc = isoMacSign(buf, macPolicy.txRole);
    }

    if (rc != ERR_OK) {

        buf->len = 0u;

        LOG_ISO("ISO[BUILD] packing/signing failed "
                "rc=%d",
                (int)rc);
    }

    /*
     * Release internal ISO field allocations.
     * The final message is now owned by ByteArray.
     */
    iso8583()->reset();

    LOG_ISO("ISO[BUILD] completed rc=%d len=%lu", (int)rc,
            (unsigned long)buf->len);

    return rc;
}

Error_t isoParse(Mti_t mti, PrCode_t prcode, TxnData* txn, ByteArray* buf,
                 void* userData) {

    const IsoTransaction* itxn;
    Iso8583*              iso;
    IsoStatus_t           ret;
    Error_t               result = ERR_NOK;
    RespCode_t            respCode;
    uint64_t              value;

    IsoMacPolicy macPolicy;

    if (!txn) {
        LOG_ISO("ISO[RESP] missing transaction");
        return ERR_NULL_PARAMETER;
    }

    txn->core.respCode = RESP_CODE_NONE;

    if (!buf || !buf->data) {
        LOG_ISO("ISO[RESP] missing receive buffer");
        return ERR_NULL_PARAMETER;
    }

    if (buf->len == 0u || buf->len > buf->capacity) {

        LOG_ISO("ISO[RESP] invalid buffer length");
        return ERR_BAD_PARAMETER;
    }

    LOG_ISO("ISO[RESP] begin: mti=%04u "
            "prcode=%lu len=%lu",
            (unsigned)mti, (unsigned long)prcode, (unsigned long)buf->len);

    itxn = isoFindTransaction(mti, prcode);

    if (!itxn || !itxn->parser) {

        LOG_ISO("ISO[RESP] parser unavailable");

        return ERR_NOT_SUPPORTED;
    }

    iso = iso8583();

    if (!iso)
        return ERR_MEMORY_ALLOCATION;

    result = ERR_NOK;

    /*
     * Unpack ISO8583 message.
     */
    ret = iso->parse(buf->data, buf->len);

    if (ret != ISO_OK) {

        LOG_ISO("ISO[RESP] unpack failed rc=%d", (int)ret);

        goto cleanup;
    }

    /*
     * Validate response identifiers.
     */
    if (validateResponseMti(mti) != ERR_OK)
        goto cleanup;

    if (validateResponseFields(txn) != ERR_OK)
        goto cleanup;

    getMacPolicy(mti, prcode, &macPolicy);

    if (isoMacVerify(buf, macPolicy.rxRole, macPolicy.rxPolicy) != ERR_OK) {

        LOG_ISO("ISO[RESP] MAC verification failed");

        goto cleanup;
    }

    /*
     * Field 39: mandatory numeric response code.
     */
    ret = readNumericField(ELEMENT_RESPONSE_CODE, 2u, &value);

    if (ret != ISO_OK) {

        LOG_ISO("ISO[RESP] invalid response code rc=%d", (int)ret);

        goto cleanup;
    }

    respCode = (RespCode_t)value;

    LOG_ISO("ISO[RESP] responseCode=%02u", (unsigned)respCode);

    /*
     * Extract optional response identifiers.
     */
    txn->core.rrn   = 0u;
    txn->core.trace = 0u;

    ret = readNumericField(ELEMENT_RETRIEVAL_REFERENCE_NUMBER, 12u, &value);

    if (ret == ISO_OK) {

        txn->core.rrn = value;

    } else if (ret != ISO_ERR_FIELD_NOT_EXIST) {

        LOG_ISO("ISO[RESP] unsupported RRN format");
    }

    ret = readNumericField(ELEMENT_AUTH_ID_RESPONSE, 6u, &value);

    if (ret == ISO_OK) {

        txn->core.trace = (uint32_t)value;

    } else if (ret != ISO_ERR_FIELD_NOT_EXIST) {

        LOG_ISO("ISO[RESP] unsupported trace format");
    }

    /*
     * A host decline is a valid response.
     * Do not execute approval-specific parsers.
     */
    if (respCode != RESP_CODE_SUCESS) {

        LOG_ISO("ISO[RESP] host response=%02u", (unsigned)respCode);

        txn->core.respCode = respCode;

        result = ERR_OK;

        goto cleanup;
    }

    /*
     * Execute transaction-specific response parser.
     */
    result = itxn->parser(txn, buf, userData);

    if (result != ERR_OK) {

        LOG_ISO("ISO[RESP] specific parser failed rc=%d", (int)result);

        goto cleanup;
    }

    /*
     * Accept approval only after successful parsing.
     */
    txn->core.respCode = respCode;

cleanup:

    /*
     * Release internal message allocations.
     * Response data must already have been copied
     * into TxnData or userData.
     */
    iso->reset();

    if (result != ERR_OK)
        txn->core.respCode = RESP_CODE_NONE;

    LOG_ISO("ISO[RESP] completed rc=%d", (int)result);

    return result;
}
