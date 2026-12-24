/* Application trace revision (diagnostics only): Request field callbacks and profile-specific conversions. Field policies and
 * SDK calls are retained; this diagnostic revision changes no payment or
 * authentication behavior.
 * Define ISO8583_TRACE_ENABLED=1 for metadata-only control-flow tracing.
 */
#include "isoHelper.h"
#include "isoTrace.h"
#include "isoPrivateData.h"
#include "isoBuildFormat.h"
#include "sys/sys.h"
#include "settings/settings.h"
#include "ped/ped.h"
#include "utility/ltv.h"
#include "utility/utility.h"
#include "utility/arith.h"
#include "magReader/magReader.h"
#include "emvMgr/emv_kahroba.h"
#include "txnMgr/magCardTxnCtx.h"
#include "version.h"



/**
 * @brief Convert EMV Track 2 (tag 57) from packed BCD to
 *        legacy-compatible ASCII representation.
 *
 * D -> '='
 * F -> 'F' (only permitted as final padding nibble)
 *
 * Example:
 *   12 34 56 D2 61 22 01 23 4F
 *   -> "123456=2612201234F"
 *
 * @note Never log the returned Track 2 contents.
 */
/* Contract: Convert the supplied bounded EMV track representation into caller-provided
 * terminated storage. Validate the existing delimiter and length rules before
 * use by the field setter.
 */
static bool emvTrack2ToString(const uint8_t* input, size_t inputLen,
                              char* output, size_t outputSize) {
    ISO_TRACE_ENTER();
    if (!input || !output || inputLen == 0u || outputSize == 0u ||
        inputLen > SIZE_MAX / 2u)
        ISO_TRACE_RETURN_BOOL(bool, (false));

    output[0] = '\0';

    size_t length       = 0u;
    size_t separatorPos = SIZE_MAX;
    size_t nibbleCount  = inputLen * 2u;
    bool   paddingFound = false;

    for (size_t i = 0u; i < nibbleCount; ++i) {
        uint8_t byte = input[i / 2u];

        uint8_t nibble =
            (i & 1u) ? (uint8_t)(byte & 0x0Fu) : (uint8_t)(byte >> 4u);

        char ch;

        if (nibble <= 9u) {
            ch = (char)('0' + nibble);

        } else if (nibble == 0x0Du) {

            if (separatorPos != SIZE_MAX)
                ISO_TRACE_RETURN_BOOL(bool, (false));

            separatorPos = length;
            ch           = '=';

        } else if (nibble == 0x0Fu) {

            /* Padding is valid only in the final low nibble. */
            if (i != nibbleCount - 1u)
                ISO_TRACE_RETURN_BOOL(bool, (false));

            ch           = 'F';
            paddingFound = true;

        } else {
            ISO_TRACE_RETURN_BOOL(bool, (false));
        }

        /* LEN_MAX_TRACK2 is the maximum logical Track 2 length.
         * Allow one extra character for the padding nibble.
         */
        if (length >= LEN_MAX_TRACK2 + (paddingFound ? 1u : 0u) ||
            length + 1u >= outputSize)
            ISO_TRACE_RETURN_BOOL(bool, (false));

        output[length++] = ch;
    }

    /* Validate Track 2 structure, excluding optional F padding. */
    size_t logicalLength = length - (paddingFound ? 1u : 0u);

    if (separatorPos == SIZE_MAX || separatorPos == 0u || separatorPos > 19u ||
        logicalLength < separatorPos + 1u + 4u + 3u)
        ISO_TRACE_RETURN_BOOL(bool, (false));

    output[length] = '\0';

    ISO_TRACE_RETURN_BOOL(bool, (true));
}

/*********************************************************************************************
 *                                                                                           *
 *                                ISO Setter Helpers
 *                                                                                           *
 ********************************************************************************************/

/* Contract: Format the numeric MTI to the protocol width and delegate to the wrapper.
 * Propagate failure rather than storing a truncated value.
 */
Error_t setMti(uint16_t mti) {
    ISO_TRACE_ENTER();
    char mtistr[5];
    if (!isoFormatFixedDecimal((uint64_t)mti, mtistr, sizeof(mtistr), 4u))
        ISO_TRACE_RETURN_STATUS(Error_t, (ERR_NOK));
    ISO_TRACE_RETURN_STATUS(Error_t, (iso8583()->setMTI((const char*)mtistr) == ISO_OK
               ? ERR_OK : ERR_NOK));
}

/* Contract: Set DE2 from the transaction-owned bounded PAN array. The wrapper owns its
 * copy; the new trace records only the local setter result.
 */
static int8_t setBit2(TxnData* data, void* userData) {
    ISO_TRACE_ENTER();
    (void)data;
    if (iso8583()->setStrBounded(ELEMENT_PAN, data->core.pan,
                                 sizeof(data->core.pan)) != ISO_OK)
        ISO_TRACE_RETURN_STATUS(int8_t, (ERR_NOK));
    LOG_ISO("| Bit 2 - (Pan) | -> %s", data->core.pan);
    ISO_TRACE_RETURN_STATUS(int8_t, (ERR_OK));
}

/* Contract: Format the transaction processing code as a fixed-width decimal string,
 * preserving leading zeros; reject values outside its width.
 */
static int8_t setBit3(TxnData* data, void* userData) {
    ISO_TRACE_ENTER();
    DEFINE_STRING(prcode, (LEN_MAX_PRCODE + 1));
    if (!isoFormatFixedDecimal((uint64_t)data->core.processCode,
                                prcode, sizeof(prcode), LEN_MAX_PRCODE))
        ISO_TRACE_RETURN_STATUS(int8_t, (ERR_NOK));
    LOG_ISO("| Bit 3 - (Process Code) | -> %s", prcode);
    if (iso8583()->setStrBounded(ELEMENT_PROCESSING_CODE, prcode, sizeof(prcode))
        != ISO_OK)
        ISO_TRACE_RETURN_STATUS(int8_t, (ERR_NOK));
    ISO_TRACE_RETURN_STATUS(int8_t, (ERR_OK));
}

/* Contract: Format the transaction amount in its configured minor-unit field width. No
 * unit conversion or amount-policy change occurs here.
 */
static int8_t setBit4(TxnData* data, void* userData) {
    ISO_TRACE_ENTER();
    DEFINE_STRING(amount, (LEN_MAX_AMOUNT + 1));
    if (!isoFormatFixedDecimal((uint64_t)data->core.amount,
                                amount, sizeof(amount), LEN_MAX_AMOUNT))
        ISO_TRACE_RETURN_STATUS(int8_t, (ERR_NOK));
    LOG_ISO("| Bit 4 - (Txn Amount) | -> %s", amount);
    if (iso8583()->setStrBounded(ELEMENT_AMOUNT_TRANSACTION, amount, sizeof(amount))
        != ISO_OK)
        ISO_TRACE_RETURN_STATUS(int8_t, (ERR_NOK));
    ISO_TRACE_RETURN_STATUS(int8_t, (ERR_OK));
}

/* Contract: Format the STAN without narrowing its numeric value before conversion.
 * Stored width matches the request-correlation snapshot.
 */
static int8_t setBit11(TxnData* data, void* userData) {
    ISO_TRACE_ENTER();
    DEFINE_STRING(stan, (LEN_MAX_STAN + 1));
    if (!isoFormatFixedDecimal((uint64_t)data->core.stan,
                                stan, sizeof(stan), LEN_MAX_STAN))
        ISO_TRACE_RETURN_STATUS(int8_t, (ERR_NOK));
    LOG_ISO("| Bit 11 - (Stan) | -> %s", stan);
    if (iso8583()->setStrBounded(ELEMENT_STAN, stan, sizeof(stan))
        != ISO_OK)
        ISO_TRACE_RETURN_STATUS(int8_t, (ERR_NOK));
    ISO_TRACE_RETURN_STATUS(int8_t, (ERR_OK));
}
/* Contract: Select the existing SDK current-time source or the transaction timestamp.
 * Write only the existing DE12 representation; SDK time contracts remain
 * external.
 */
static int8_t setBit12(TxnData* data, void* userData) {
    ISO_TRACE_ENTER();
    (void)data;
    DEFINE_STRING(timeStr, 6 + 1);
    if (data->dateTime == 0) {
        LOG_ISO(" Setting Bit 13: txn data has no date time information. "
                "setting current time.");
        DateTime* dt = OOP_CALL(sys(), getDateTime);
        memcpy(timeStr, dt->time, 6);
    } else {
        LOG_ISO(" Setting Bit 13: txn data has date time information.");
        uint64_t dt = data->dateTime;
        uint32_t itime, idate;
        unpackDateTime(&dt, &idate, &itime);
        timeToRawStr(itime, timeStr, sizeof(timeStr));
    }
    if (iso8583()->setStrBounded(ELEMENT_TIME_LOCAL_TRANSACTION, timeStr, sizeof(timeStr))
        != ISO_OK)
        ISO_TRACE_RETURN_STATUS(int8_t, (ERR_NOK));
    LOG_ISO("| Bit 12 - (Time) | -> %s", timeStr);
    ISO_TRACE_RETURN_STATUS(int8_t, (ERR_OK));
}

/* Contract: Select the existing SDK current-date source or transaction timestamp and
 * produce the configured DE13 representation. Do not introduce calendar policy
 * in this setter.
 */
static int8_t setBit13(TxnData* data, void* userData) {
    ISO_TRACE_ENTER();
    (void)data;
    DEFINE_STRING(dateStr, 4 + 1);
    if (data->dateTime == 0) {
        LOG_ISO(" Setting Bit 13: txn data has no date time information. "
                "setting current date.");
        DateTime* dt = OOP_CALL(sys(), getDateTime);
        memcpy(dateStr, dt->date + 2, 4);
    } else {
        LOG_ISO(" Setting Bit 13: txn data has date time information.");
        DEFINE_STRING(dateTmp, 12);
        uint64_t dt = data->dateTime;
        uint32_t itime, idate;
        unpackDateTime(&dt, &idate, &itime);
        dateToRawStr(idate, dateTmp, sizeof(dateTmp));
        memcpy(dateStr, dateTmp + 4, 4);
    }
    if (iso8583()->setStrBounded(ELEMENT_DATE_LOCAL_TRANSACTION, dateStr, sizeof(dateStr))
        != ISO_OK)
        ISO_TRACE_RETURN_STATUS(int8_t, (ERR_NOK));
    LOG_ISO("| Bit 13 - (Date) | -> %s", dateStr);
    ISO_TRACE_RETURN_STATUS(int8_t, (ERR_OK));
}

/* Contract: Select the existing host-specific POS entry mode based on the transaction
 * type. Copy the configured literal through the bounded setter.
 */
static int8_t setBit22(TxnData* data, void* userData) {
    ISO_TRACE_ENTER();
    (void)data;
    char* pem;
    if (data->core.txnType == TXN_KAHROBA_PURCHASE) {
        pem = "070";
    } else {
        pem = "021";
    }
    if (iso8583()->setStrBounded(ELEMENT_POS_ENTRY_MODE, pem, sizeof("070"))
        != ISO_OK)
        ISO_TRACE_RETURN_STATUS(int8_t, (ERR_NOK));
    LOG_ISO("| Bit 22 - (Pos Entry Mode) | -> %s", pem);
    ISO_TRACE_RETURN_STATUS(int8_t, (ERR_OK));
}

/* Contract: Set the current profile default card sequence field. This trace-only
 * revision does not revise the host-specific value.
 */
static int8_t setBit23(TxnData* data, void* userData) {
    ISO_TRACE_ENTER();
    (void)data;
    if (iso8583()->setStrBounded(ELEMENT_CARD_SEQUENCE_NUMBER, "000", sizeof("000"))
        != ISO_OK)
        ISO_TRACE_RETURN_STATUS(int8_t, (ERR_NOK));
    LOG_ISO("| Bit 23 - Card Sequence NUmber) | -> %s", "000");
    ISO_TRACE_RETURN_STATUS(int8_t, (ERR_OK));
}

/* Contract: Use the configured NII and existing decimal field convention. Reject values
 * that cannot fit the requested width.
 */
static int8_t setBit24(TxnData* data, void* userData) {
    ISO_TRACE_ENTER();
    (void)data;
    DEFINE_STRING(nii, 8);
    if (!isoFormatFixedDecimal((uint64_t)settings()->server.mainServerNii,
                                nii, sizeof(nii), 4u))
        ISO_TRACE_RETURN_STATUS(int8_t, (ERR_NOK));
    if (iso8583()->setStrBounded(ELEMENT_NETWORK_INTL_ID, nii, sizeof(nii))
        != ISO_OK)
        ISO_TRACE_RETURN_STATUS(int8_t, (ERR_NOK));
    LOG_ISO("| Bit 24 - (NII) | -> %s", nii);
    ISO_TRACE_RETURN_STATUS(int8_t, (ERR_OK));
}

/* Contract: Select the existing POS condition code for the transaction route. Leave the
 * host-profile constants unchanged.
 */
static int8_t setBit25(TxnData* data, void* userData) {
    ISO_TRACE_ENTER();
    (void)data;
    char* pcc;
    if (data->core.txnType == TXN_KAHROBA_PURCHASE) {
        pcc = "00";
    } else {
        pcc = "14";
    }
    if (iso8583()->setStrBounded(ELEMENT_POS_CONDITION_CODE, pcc, sizeof("00"))
        != ISO_OK)
        ISO_TRACE_RETURN_STATUS(int8_t, (ERR_NOK));
    LOG_ISO("| Bit 25 - (PCC) | -> %s", pcc);
    ISO_TRACE_RETURN_STATUS(int8_t, (ERR_OK));
}

/* Contract: Use configured acquiring institution identifier or the existing fallback.
 * The readable source span is selected together with the pointer.
 */
static int8_t setBit32(TxnData* data, void* userData) {
    ISO_TRACE_ENTER();
    (void)data;
    const char* IIN = settings()->terminal.acquirerIIN;
    size_t iinCapacity = sizeof(settings()->terminal.acquirerIIN);
    if (IIN[0] == 0) {
        IIN = "000000000";
        iinCapacity = sizeof("000000000");
    }
    if (iso8583()->setStrBounded(ELEMENT_ACQUIRING_INSTITUTION_ID,
                                 IIN, iinCapacity) != ISO_OK)
        ISO_TRACE_RETURN_STATUS(int8_t, (ERR_NOK));
    LOG_ISO("| Bit 32 - (IIN) | -> %s", IIN);
    ISO_TRACE_RETURN_STATUS(int8_t, (ERR_OK));
}

/* Contract: Build the existing transaction-specific track representation in bounded
 * storage and pass it to the wrapper. Do not trace track contents or change
 * SDK/card-data behavior.
 */
static int8_t setBit35(TxnData* data, void* userData) {
    ISO_TRACE_ENTER();
    if (!data || !userData) {
        LOG_ISO("ISO Bit35: missing transaction/card context");
        ISO_TRACE_RETURN_STATUS(int8_t, (ERR_NOK));
    }

    /* NFC / Kahroba */
    if (data->core.txnType == TXN_KAHROBA_PURCHASE ||
        data->core.txnType == TXN_KAHROBA_BALANCE) {
        const KahrobaTxnSession* session = (const KahrobaTxnSession*)userData;

        if (!session || !session->emvReady) {
            LOG_ISO("ISO Bit35: EMV context unavailable");
            ISO_TRACE_RETURN_STATUS(int8_t, (ERR_NOK));
        }

        const KahrobaCardData* card = &session->emv.card;

        if (card->track2Len == 0u || card->track2Len > sizeof(card->track2)) {
            LOG_ISO("ISO Bit35: invalid EMV Track2 length");
            ISO_TRACE_RETURN_STATUS(int8_t, (ERR_NOK));
        }

        char track2[LEN_MAX_TRACK2 + 2u] = {0};

        if (!emvTrack2ToString(session->emv.card.track2,
                               session->emv.card.track2Len, track2,
                               sizeof(track2))) {

            LOG_ISO("ISO Bit35: EMV Track2 conversion failed");
            ISO_TRACE_RETURN_STATUS(int8_t, (ERR_NOK));
        }

        IsoStatus_t status = iso8583()->setStrBounded(
            ELEMENT_TRACK2, track2, sizeof(track2));

        LOG_ISO("| Bit 35 - (Track2:NFC) | -> %s", track2);

        /* Clear the temporary sensitive string. */
        volatile char* p = (volatile char*)track2;

        for (size_t i = 0u; i < sizeof(track2); ++i)
            p[i] = 0;

        ISO_TRACE_RETURN_STATUS(int8_t, (status == ISO_OK ? ERR_OK : ERR_NOK));
    }

    /* Magnetic card: use data captured during card input. */
    const MagCardTxnContext* mag = (const MagCardTxnContext*)userData;

    if (!mag->ready || mag->track2Len == 0u ||
        mag->track2Len > LEN_MAX_TRACK2) {

        LOG_ISO("ISO Bit35: invalid magnetic context");
        ISO_TRACE_RETURN_STATUS(int8_t, (ERR_NOK));
    }

    /*
     * Preserve the current legacy magnetic encoding:
     * pad to LEN_MAX_TRACK2 characters, then append 'F'.
     *
     * Confirm this format against your host specification
     * before changing it.
     */
    char track2[LEN_MAX_TRACK2 + 2u] = {0};

    memset(track2, '0', LEN_MAX_TRACK2);
    memcpy(track2, mag->track2, mag->track2Len);

    track2[LEN_MAX_TRACK2]      = 'F';
    track2[LEN_MAX_TRACK2 + 1u] = '\0';

    IsoStatus_t status = iso8583()->setStrBounded(
        ELEMENT_TRACK2, track2, sizeof(track2));

    LOG_ISO("ISO Bit35: magnetic Track2 set, source length=%lu",
            (unsigned long)mag->track2Len);

    volatile char* p = (volatile char*)track2;
    for (size_t i = 0u; i < sizeof(track2); ++i)
        p[i] = 0;

    ISO_TRACE_RETURN_STATUS(int8_t, (status == ISO_OK ? ERR_OK : ERR_NOK));
}

/* Contract: Represent the transaction retrieval reference using the existing converter
 * and bounded field setter. The diagnostic trace records only the local
 * result.
 */
static int8_t setBit37(TxnData* data, void* userData) {
    ISO_TRACE_ENTER();
    (void)data;
    DEFINE_STRING(rrn, LEN_MAX_UINT_64);
    LOG_DEBUG("rrn before converting  = %llu", data->core.rrn);
    U64_TO_STRING(&data->core.rrn, rrn);
    if (iso8583()->setStrBounded(ELEMENT_RETRIEVAL_REFERENCE_NUMBER, rrn, sizeof(rrn))
        != ISO_OK)
        ISO_TRACE_RETURN_STATUS(int8_t, (ERR_NOK));
    LOG_ISO("| Bit 37 - (RRN) | -> %s", rrn);
    ISO_TRACE_RETURN_STATUS(int8_t, (ERR_OK));
}

/* Contract: Copy the configured terminal identifier through the bounded setter; the
 * correlation snapshot reads the actual built value.
 */
static int8_t setBit41(TxnData* data, void* userData) {
    ISO_TRACE_ENTER();
    (void)data;
    if (iso8583()->setStrBounded(ELEMENT_TERMINAL_ID, settings()->terminal.terminalId, sizeof(settings()->terminal.terminalId))
        != ISO_OK)
        ISO_TRACE_RETURN_STATUS(int8_t, (ERR_NOK));
    LOG_ISO("| Bit 41 - (Terminal ID) | -> %s",
            settings()->terminal.terminalId);
    ISO_TRACE_RETURN_STATUS(int8_t, (ERR_OK));
}
/* Contract: Copy the configured merchant identifier using the real array capacity. Do
 * not assume a pointer establishes a readable buffer size.
 */
static int8_t setBit42(TxnData* data, void* userData) {
    ISO_TRACE_ENTER();
    (void)data;
    if (iso8583()->setStrBounded(ELEMENT_CARD_ACCEPTOR_ID, settings()->terminal.merchantId, sizeof(settings()->terminal.merchantId))
        != ISO_OK)
        ISO_TRACE_RETURN_STATUS(int8_t, (ERR_NOK));
    LOG_ISO("| Bit 42 - (Merchant ID) | -> %s",
            settings()->terminal.merchantId);
    ISO_TRACE_RETURN_STATUS(int8_t, (ERR_OK));
}

/* Contract: Collect existing terminal/version and transaction-specific LTV inputs, check
 * encoder status and exact output length, and store the complete encoded
 * field.
 */
static int8_t setBit48(TxnData* data, void* userData) {
    ISO_TRACE_ENTER();
    (void)userData;
    if (!data || !sys())
        ISO_TRACE_RETURN_STATUS(int8_t, (ERR_NOK));

    DEFINE_STRING(sn, 32);
    OOP_CALL(sys(), getSN, sn, sizeof(sn));
    if (sn[0] == 0 || memchr(sn, 0, sizeof(sn)) == NULL)
        ISO_TRACE_RETURN_STATUS(int8_t, (ERR_NOK));

    DEFINE_STRING(privateData, 128);
    size_t encodedLen = 0;
    IsoPrivateDataRequest request = {
        .kind = ISO_PRIVATE_COMMON,
        .serial = sn,
        .version = APP_VERSION,
    };

    if (data->core.processCode == PRC_BILL_PAYMENT) {
        request.kind = ISO_PRIVATE_BILL;
        request.billId = data->extention.bill.billId;
        request.paymentId = data->extention.bill.paymentId;
    } else if (data->core.processCode == PRC_VOUCHER ||
               data->core.processCode == PRC_TOPUP) {
        request.kind = data->core.processCode == PRC_VOUCHER
                           ? ISO_PRIVATE_VOUCHER : ISO_PRIVATE_TOPUP;
        request.operatorCode = (uintmax_t)data->extention.charge.op;
        request.amount = data->core.amount;
        if (request.kind == ISO_PRIVATE_TOPUP) {
            request.phone = data->extention.charge.phoneNumber;
            LOG_ISO("Phone number = %s", data->extention.charge.phoneNumber);
        }
    }

    LtvError_t status = isoBuildPrivateData(&request, privateData,
                                            sizeof(privateData), &encodedLen);
    if (status != LTV_OK)
        ISO_TRACE_RETURN_STATUS(int8_t, (ERR_NOK));
    if (iso8583()->setBin(ELEMENT_ADDITIONAL_DATA_PRIVATE, privateData,
                          encodedLen) != ISO_OK)
        ISO_TRACE_RETURN_STATUS(int8_t, (ERR_NOK));
    LOG_ISO("Bit 48 | (Private Data): %s", privateData);
    ISO_TRACE_RETURN_STATUS(int8_t, (ERR_OK));
}

/* Contract: Set the current profile currency code through the bounded setter. No new
 * currency selection or conversion is performed.
 */
static int8_t setBit49(TxnData* data, void* userData) {
    ISO_TRACE_ENTER();
    (void)data;
    char* currency = "364";
    if (iso8583()->setStrBounded(ELEMENT_CURRENCY_CODE_TRANSACTION, currency, sizeof("364"))
        != ISO_OK)
        ISO_TRACE_RETURN_STATUS(int8_t, (ERR_NOK));
    LOG_ISO("Bit 49 | (Currency Code): %s", currency);
    ISO_TRACE_RETURN_STATUS(int8_t, (ERR_OK));
}

/* Contract: Preserve the existing SDK-managed transaction-specific PIN-field behavior
 * and result handling. Optional tracing records only local control flow, never
 * PIN data.
 */
static int8_t setBit52(TxnData* data, void* userData) {
    ISO_TRACE_ENTER();
    (void)data;
    /* NFC / Kahroba */
    if (data->core.txnType == TXN_KAHROBA_PURCHASE) {
        const KahrobaTxnSession* session = (const KahrobaTxnSession*)userData;

        if (!session || !session->emvReady) {
            LOG_ISO("ISO Bit52: EMV context unavailable");
            ISO_TRACE_RETURN_STATUS(int8_t, (ERR_NOK));
        }

        if (!*session->hostPinRequired) {
            ISO_TRACE_RETURN_STATUS(int8_t, (ERR_OK));
        }
    }

    DEFINE_STRING(pinblock, 24);
    LOG_ISO("ISO Bit52: get pinblock for pan = %s", data->core.pan);
    PedErr_t pederr = OOP_CALL(ped(), getPinBlock, data->core.pan, pinblock,
                               sizeof(pinblock));
    RETURN_VALUE_IF_NOT(pederr, PED_ERR_OK, ISO_TRACE_GUARD_STATUS(ERR_NOK), ERR_NOK);
    if (LEN_MAX_PIN_BLOCK > sizeof(pinblock) ||
        iso8583()->setBin(ELEMENT_PIN_DATA, pinblock, LEN_MAX_PIN_BLOCK)
            != ISO_OK)
        ISO_TRACE_RETURN_STATUS(int8_t, (ERR_NOK));
    DEFINE_STRING(pbh, 24);
    bytesToHex(pinblock, 8, pbh, sizeof(pbh));
    LOG_ISO("Bit 52 | (Pin Block): %s", pbh);
    ISO_TRACE_RETURN_STATUS(int8_t, (ERR_OK));
}

/* Contract: Select the existing profile security-control representation for the
 * transaction route. This diagnostic revision does not alter its contents or
 * security policy.
 */
static int8_t setBit53(TxnData* data, void* userData) {
    ISO_TRACE_ENTER();
    (void)data;
    char* sci;
    if (data->core.txnType == TXN_REVERSE) {
        sci = SecRelControlInfoReverse;
    } else {
        sci = SecRelControlInfo;
    }
    if (iso8583()->setStr(ELEMENT_SECURITY_CONTROL_INFO, sci)
        != ISO_OK)
        ISO_TRACE_RETURN_STATUS(int8_t, (ERR_NOK));
    LOG_ISO("Bit 53 | (Security Control Info): %s", sci);
    ISO_TRACE_RETURN_STATUS(int8_t, (ERR_OK));
}

/**
 * @brief Set ISO8583 DE55 - Integrated Circuit Card (ICC) Data.
 *
 * For Kahroba transactions, userData points to the active
 * KahrobaEmvContext containing the binary EMV TLV payload.
 *
 * The field must be passed as binary data with an explicit length.
 * Never log its contents.
 *
 * @return ERR_OK on success, ERR_NOK on failure.
 */
/* Contract: Verify the existing transaction context, field span and authorized-amount
 * requirements before storing the exact binary EMV payload. Leave the EMV and
 * SDK policy unchanged.
 */
static int8_t setBit55(TxnData* data, void* userData) {
    ISO_TRACE_ENTER();
    if (!data || !userData) {
        LOG_ISO("ISO Bit55: invalid arguments");
        ISO_TRACE_RETURN_STATUS(int8_t, (ERR_NOK));
    }

    if (data->core.txnType != TXN_KAHROBA_PURCHASE &&
        data->core.txnType != TXN_KAHROBA_BALANCE) {
        LOG_ISO("ISO Bit55: unsupported transaction type=%d",
                (int)data->core.txnType);
        ISO_TRACE_RETURN_STATUS(int8_t, (ERR_NOK));
    }

    const KahrobaTxnSession* session = (const KahrobaTxnSession*)userData;

    if (!session->emvReady || session->field55Len == 0u ||
        session->field55Len > sizeof(session->field55) ||
        session->field55Len > UINT16_MAX) {

        LOG_ISO("ISO Bit55: invalid EMV data");
        ISO_TRACE_RETURN_STATUS(int8_t, (ERR_NOK));
    }

    /* Amount must match the amount used to generate ARQC. */
    if (data->core.amount != session->emv.authorizedAmount) {
        LOG_ISO("ISO Bit55: transaction amount mismatch");
        ISO_TRACE_RETURN_STATUS(int8_t, (ERR_NOK));
    }

    /* An online authorization request requires ARQC. */
    if ((session->emv.acResult.cid & 0xC0u) != 0x80u) {
        LOG_ISO("ISO Bit55: expected ARQC, CID=%02X",
                (unsigned)session->emv.acResult.cid);
        ISO_TRACE_RETURN_STATUS(int8_t, (ERR_NOK));
    }

    /*
     * Pass the original binary TLV payload to DE55.
     *
     * iso8583()->setBin() must accept the complete binary
     * payload, with no ASCII-hex conversion.
     */
    if (iso8583()->setBin(ELEMENT_ICC_DATA, session->field55,
                          session->field55Len) != ISO_OK)
        ISO_TRACE_RETURN_STATUS(int8_t, (ERR_NOK));

    LOG_ISO("ISO Bit55: set successfully, length=%lu",
            (unsigned long)session->field55Len);

    ISO_TRACE_RETURN_STATUS(int8_t, (ERR_OK));
}

/* Contract: Read a required DE48 through the internal borrowed-field decoder, preserving
 * its local error. No temporary copy is allocated.
 */
static int8_t getBit48(TxnData* data, void* userData) {
    ISO_TRACE_ENTER();
    (void)userData;
    ISO_TRACE_RETURN_STATUS(int8_t, (isoDecodeMerchantField(data, false)));
}

/* Contract: Preserve the existing SDK MAC-generation path and result handling. Optional
 * trace operates only at the function and local-status level; it does not
 * expose inputs or outputs.
 */
static int8_t setMac(TxnData* data, uint8_t feild) {
    ISO_TRACE_ENTER();
    (void)data;
    DEFINE_BYTE_ARRAY(mac, LEN_MAX_ISO_MAC + 1);
    DEFINE_BYTE_ARRAY(macHex, LEN_MAX_ISO_MAC + 1);
    if (iso8583()->setBin(feild, mac, LEN_MAX_ISO_MAC) != ISO_OK)
        ISO_TRACE_RETURN_STATUS(int8_t, (ERR_NOK));
    DEFINE_BYTE_ARRAY(tmpBuf, ISO_MAX_BUFFER);
    size_t packedLen;
    RETURN_VALUE_IF_NOT(iso8583()->pack(tmpBuf, sizeof(tmpBuf), &packedLen), ISO_OK, ISO_TRACE_GUARD_STATUS(ERR_NOK), ERR_NOK);
    RETURN_VALUE_IF_NOT((packedLen < LEN_MAX_ISO_MAC), false, ISO_TRACE_GUARD_STATUS(ERR_NOK), ERR_NOK);
    LOG_ISO("ISO Build mac: packed len = %u", packedLen);
    PedErr_t pedErr =
        ped()->getMac(16, tmpBuf, packedLen - LEN_MAX_ISO_MAC, mac);
    RETURN_VALUE_IF_NOT(pedErr, PED_ERR_OK, ISO_TRACE_GUARD_STATUS(ERR_NOK), ERR_NOK);
    bytesToHex(mac, 4, macHex, sizeof(macHex));
    LOG_ISO("ISO Build mac: mac hex = %s", macHex);
    if (iso8583()->setBin(feild, macHex, LEN_MAX_ISO_MAC) != ISO_OK)
        ISO_TRACE_RETURN_STATUS(int8_t, (ERR_NOK));
    ISO_TRACE_RETURN_STATUS(int8_t, (ERR_OK));
}

/* Contract: Delegate to the existing MAC-field helper for the configured primary MAC
 * element. No new cryptographic behavior is introduced.
 */
static int8_t setBit64(TxnData* data, void* userData) {
    ISO_TRACE_ENTER();
    ISO_TRACE_RETURN_STATUS(int8_t, (setMac(data, ELEMENT_MAC)));
}

// static int8_t setBit90(TxnData* data) {
//     DEFINE_STRING(mtistr, (LEN_MAX_MTI + 1));
//     prependZerosInt(data->core.mti, LEN_MAX_MTI, mtistr, sizeof(mtistr));
//     mtistr[LEN_MAX_MTI] = 0;

//     DEFINE_STRING(stan, (LEN_MAX_STAN + 1));
//     uint16_t istan = data->core.stan;
//     prependZerosInt(istan, LEN_MAX_STAN, stan, sizeof(stan));
//     stan[LEN_MAX_STAN] = 0;

//     uint32_t date, time;
//     uint64_t dateTime = data->dateTime;
//     DEFINE_STRING(dtStr, 24);
//     unpackDateTime(&dateTime, &date, &time);
//     dateTimeToRawStr(date, time, dtStr, sizeof(dtStr));

//     DEFINE_STRING(paddedIin, 12);
//     if (strlen(settings()->terminal.acquirerIIN) > 0) {
//         snprintf(paddedIin, sizeof(paddedIin), "%011s",
//                  settings()->terminal.acquirerIIN);
//     } else {
//         snprintf(paddedIin, sizeof(paddedIin), "%s", "00000000000");
//     }

//     DEFINE_STRING(forwardingId, 12);
//     snprintf(forwardingId, sizeof(forwardingId), "%s", "00000");
//     memcpy(forwardingId, data->core.pan, 6);

//     DEFINE_STRING(feild, 128);
//     int idx = 0;
//     memcpy(feild, mtistr, 4);
//     idx += 4;
//     memcpy(feild + idx, stan, LEN_MAX_STAN);
//     idx += LEN_MAX_STAN;
//     memcpy(feild + idx, dtStr + 4, 10);
//     idx += 10;
//     memcpy(feild + idx, paddedIin, 11);
//     idx += 11;
//     memcpy(feild + idx, forwardingId, 11);

//     iso8583()->setStr(ELEMENT_ORIGINAL_DATA_ELEMENTS, (const
//     DL_UINT8*)feild); LOG_ISO("Bit 90 | (Original Data Elements): %s",
//     feild); return ERR_OK;
// }

/*
 * Format an institution ID as eleven numeric characters.
 * Empty IDs are rejected; supply "00000000000" explicitly if the
 * protocol permits an absent institution ID to be represented by zeros.
 */
/* Contract: Validate and format one institution-identifier component to the existing
 * fixed-width DE90 representation. Reject invalid or oversized values.
 */
static bool formatBit90Id(const char* source, char out[12]) {
    ISO_TRACE_ENTER();
    if (!source) {
        ISO_TRACE_RETURN_BOOL(bool, (false));
    }

    size_t length = 0;

    while (source[length] != '\0') {
        if (length >= 11 || source[length] < '0' || source[length] > '9') {
            ISO_TRACE_RETURN_BOOL(bool, (false));
        }

        ++length;
    }

    if (length == 0) {
        ISO_TRACE_RETURN_BOOL(bool, (false));
    }

    memset(out, '0', 11);
    memcpy(out + 11 - length, source, length);
    out[11] = '\0';

    ISO_TRACE_RETURN_BOOL(bool, (true));
}

/*
 * Set field 90 from the ORIGINAL transaction.
 *
 * data->core.mti must still contain the original MTI.
 * data->core.stan must still contain the original STAN.
 *
 * Assumes dateTimeToRawStr() produces YYYYMMDDhhmmss.
 * The resulting string is checked before extracting MMDDhhmmss.
 *
 * acquirerIin:  original field 32.
 * forwardingId: original field 33.
 */
/* Contract: Build the existing original-data reference from the original transaction and
 * configured values, validating component widths before committing the
 * assembled field.
 */
static int8_t setBit90(TxnData* data, void* userData) {
    ISO_TRACE_ENTER();
    if (!data) {
        LOG_ISO("Bit90: original transaction is NULL");
        ISO_TRACE_RETURN_STATUS(int8_t, (ERR_NOK));
    }

    /* Validate before formatting; never truncate original identifiers. */
    if ((uint64_t)data->core.stan > 999999ULL) {
        LOG_ISO("Bit90: original MTI or STAN exceeds field width");
        ISO_TRACE_RETURN_STATUS(int8_t, (ERR_NOK));
    }

    char mti[5];
    char stan[7];

    if (snprintf(mti, sizeof(mti), "%04lu", (unsigned long)200) != 4 ||
        snprintf(stan, sizeof(stan), "%06lu", (unsigned long)data->core.stan) !=
            6) {
        LOG_ISO("Bit90: MTI or STAN formatting failed");
        ISO_TRACE_RETURN_STATUS(int8_t, (ERR_NOK));
    }

    uint32_t date           = 0;
    uint32_t time           = 0;
    uint64_t packedDateTime = data->dateTime;

    char dateTimeText[24] = {0};

    unpackDateTime(&packedDateTime, &date, &time);
    dateTimeToRawStr(date, time, dateTimeText, sizeof(dateTimeText));

    /* Require exactly YYYYMMDDhhmmss before removing the year. */
    for (size_t i = 0; i < 14; ++i) {
        if (dateTimeText[i] < '0' || dateTimeText[i] > '9') {
            LOG_ISO("Bit90: invalid original date/time format");
            ISO_TRACE_RETURN_STATUS(int8_t, (ERR_NOK));
        }
    }

    if (dateTimeText[14] != '\0') {
        LOG_ISO("Bit90: original date/time must contain fourteen digits");
        ISO_TRACE_RETURN_STATUS(int8_t, (ERR_NOK));
    }

    char acquiring[12];
    char forwarding[12];

    char* acquirerIin = strlen(settings()->terminal.acquirerIIN) != 0
                            ? settings()->terminal.acquirerIIN
                            : "000000000";

    DEFINE_STRING(forwardingId, 6 + 1);
    memcpy(forwardingId, data->core.pan, 6);

    if (!formatBit90Id(acquirerIin, acquiring)) {
        LOG_ISO("Bit90: invalid original field 32");
        ISO_TRACE_RETURN_STATUS(int8_t, (ERR_NOK));
    }

    if (!formatBit90Id(forwardingId, forwarding)) {
        LOG_ISO("Bit90: invalid original field 33");
        ISO_TRACE_RETURN_STATUS(int8_t, (ERR_NOK));
    }

    char field[43];

    memcpy(field, mti, 4);
    memcpy(field + 4, stan, 6);
    memcpy(field + 10, dateTimeText + 4, 10);
    memcpy(field + 20, acquiring, 11);
    memcpy(field + 31, forwarding, 11);

    field[42] = '\0';

    if (iso8583()->setStrBounded(ELEMENT_ORIGINAL_DATA_ELEMENTS, field,
                                 sizeof(field)) != ISO_OK)
        ISO_TRACE_RETURN_STATUS(int8_t, (ERR_NOK));

    LOG_ISO("Bit 90 | (Original Data Elements): %s", field);

    ISO_TRACE_RETURN_STATUS(int8_t, (ERR_OK));
}

/* Contract: Apply the existing profile-specific DE116 value through a bounded setter. No
 * host constant or transaction behavior is changed.
 */
static int8_t setBit116(TxnData* data, void* userData) {
    ISO_TRACE_ENTER();
    (void)data;
    const char rn[] = "73000d02116";
    if (iso8583()->setStrBounded(ELEMENT_RESERVED_NATIONAL_116, rn, sizeof(rn))
        != ISO_OK)
        ISO_TRACE_RETURN_STATUS(int8_t, (ERR_NOK));
    LOG_ISO("Bit 116 | (Reserved National): %s", rn);
    ISO_TRACE_RETURN_STATUS(int8_t, (ERR_OK));
}

/* Contract: Delegate to the existing MAC-field helper for the configured secondary MAC
 * element. Preserve its local error result.
 */
static int8_t setBit128(TxnData* data, void* userData) {
    ISO_TRACE_ENTER();
    ISO_TRACE_RETURN_STATUS(int8_t, (setMac(data, ELEMENT_MAC_2)));
}

const IsoFeildsFunc isoHelper[] = {
    /******************************************************************/
    /*BIT 2: ELEMENT_PAN */
    /******************************************************************/
    {.feild = 2, .set = setBit2, .get = NULL},
    /******************************************************************/
    /*BIT 3: ELEMENT_PROCESSING_CODE */
    /******************************************************************/
    {.feild = 3, .set = setBit3, .get = NULL},
    /******************************************************************/
    /*BIT 4: ELEMENT_AMOUNT_TRANSACTION */
    /******************************************************************/
    {.feild = 4, .set = setBit4, .get = NULL},
    /******************************************************************/
    /*BIT 11: ELEMENT_STAN */
    /******************************************************************/
    {.feild = 11, .set = setBit11, .get = NULL},
    /******************************************************************/
    /*BIT 12: ELEMENT_TIME_LOCAL_TRANSACTION */
    /******************************************************************/
    {.feild = 12, .set = setBit12, .get = NULL},
    /******************************************************************/
    /*BIT 13: ELEMENT_DATE_LOCAL_TRANSACTION */
    /******************************************************************/
    {.feild = 13, .set = setBit13, .get = NULL},
    /******************************************************************/
    /*BIT 22: ELEMENT_POS_ENTRY_MODE */
    /******************************************************************/
    {.feild = 22, .set = setBit22, .get = NULL},
    /******************************************************************/
    /*BIT 23: ELEMENT_CARD_SEQUENCE_NUMBER */
    /******************************************************************/
    {.feild = 23, .set = setBit23, .get = NULL},
    /******************************************************************/
    /*BIT 24: ELEMENT_NETWORK_INTL_ID */
    /******************************************************************/
    {.feild = 24, .set = setBit24, .get = NULL},
    /******************************************************************/
    /*BIT 25: ELEMENT_POS_CONDITION_CODE */
    /******************************************************************/
    {.feild = 25, .set = setBit25, .get = NULL},
    /******************************************************************/
    /*BIT 32: ELEMENT_ACQUIRING_INSTITUTION_ID */
    /******************************************************************/
    {.feild = 32, .set = setBit32, .get = NULL},
    /******************************************************************/
    /*BIT 35: ELEMENT_TRACK2 */
    /******************************************************************/
    {.feild = 35, .set = setBit35, .get = NULL},
    /******************************************************************/
    /*BIT 37: ELEMENT_RETRIEVAL_REFERENCE_NUMBER */
    /******************************************************************/
    {.feild = 37, .set = setBit37, .get = NULL},
    /******************************************************************/
    /*BIT 41: ELEMENT_TERMINAL_ID */
    /******************************************************************/
    {.feild = 41, .set = setBit41, .get = NULL},
    /******************************************************************/
    /*BIT 42: ELEMENT_CARD_ACCEPTOR_ID */
    /******************************************************************/
    {.feild = 42, .set = setBit42, .get = NULL},
    /******************************************************************/
    /*BIT 48: ELEMENT_ADDITIONAL_DATA_PRIVATE */
    /******************************************************************/
    {.feild = 48, .set = setBit48, .get = NULL},
    /******************************************************************/
    /*BIT 49: ELEMENT_CURRENCY_CODE_TRANSACTION */
    /******************************************************************/
    {.feild = 49, .set = setBit49, .get = NULL},
    /******************************************************************/
    /*BIT 52: ELEMENT_PIN_DATA */
    /******************************************************************/
    {.feild = 52, .set = setBit52, .get = NULL},
    /******************************************************************/
    /*BIT 53: ELEMENT_SECURITY_CONTROL_INFO */
    /******************************************************************/
    {.feild = 53, .set = setBit53, .get = NULL},
    /******************************************************************/
    /* BIT 55: ELEMENT_ICC_DATA */
    /******************************************************************/
    {.feild = ELEMENT_ICC_DATA, .set = setBit55, .get = NULL},
    /******************************************************************/
    /*BIT 64: ELEMENT_MAC */
    /******************************************************************/
    {.feild = 64, .set = setBit64, .get = NULL},
    /******************************************************************/
    /*BIT 90: ELEMENT_ORIGINAL_DATA_ELEMENTS */
    /******************************************************************/
    {.feild = 90, .set = setBit90, .get = NULL},
    /******************************************************************/
    /*BIT 116: ELEMENT_RESERVED_NATIONAL_116 */
    /******************************************************************/
    {.feild = 116, .set = setBit116, .get = NULL},
    /******************************************************************/
    /*BIT 64: ELEMENT_MAC_2 */
    /******************************************************************/
    {.feild = 128, .set = setBit128, .get = NULL},
};

const size_t isoHelperCount = sizeof(isoHelper) / sizeof(isoHelper[0]);
