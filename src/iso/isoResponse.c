/* Application trace revision (diagnostics only): Single-outstanding-request correlation and common response orchestration.
 * Host DE39, local status and transaction completion are deliberately
 * distinct.
 * Failure diagnostics use the existing ISO8583 logger category.
 */
#include "isoHandler.h"
#include "isoRequestContext.h"
#include "isoBuildFormat.h"
#include "logger.h"
#include <string.h>

/* Same single-flight lifecycle as the ISO8583 singleton. Store only the
   minimum correlation metadata, not request payloads or transaction pointers. */
typedef struct {
    bool valid;
    Mti_t mti;
    PrCode_t prcode;
    char expectedMti[5];
    char processCode[7];
    char stan[7];
    char terminalId[9];
} RequestContext;

static RequestContext pending;

/* Contract: Discard the outstanding in-memory request correlation snapshot. Does not
 * perform a financial reversal, settlement or transaction state change.
 */
void isoForgetRequest(void) {
    pending = (RequestContext){0};
}

/* Contract: Verify exactly the requested number of decimal characters and the
 * terminator. Use only a readable bounded string from the preceding getter or
 * formatter.
 */
static bool digits(const char* text, size_t width) {
    for (size_t i = 0; i < width; ++i)
        if (text[i] < '0' || text[i] > '9') {
            return false;
        }
    return text[width] == '\0';
}

/* Confirmed request/advice mapping; only routes currently registered by
   isoFindTransaction are called here. Never infer from processCode (which
   may be the signed route sentinel -1 for settlement/reversal). */
/* Contract: Resolve the user-confirmed response MTI for a registered request/advice
 * type. Reject unsupported mappings.
 */
static bool expectedResponseMti(Mti_t request, char out[5]) {
    Mti_t response;
    switch (request) {
        case MTI_AUTH_REQ:   response = MTI_AUTH_RESP; break;
        case MTI_FIN_REQ:    response = MTI_FIN_RESP; break;
        case MTI_FIN_ADVICE: response = MTI_FIN_ADVICE_RESP; break;
        case MTI_REV_ADVICE: response = MTI_REV_ADVICE_RESP; break;
        case MTI_NET_REQ:    response = MTI_NET_RESP; break;
        default:
            return false;
    }
    return isoFormatFixedDecimal((uint64_t)response, out, 5, 4);
}

/* The request setters use exact-width numeric DE3/DE11. DE41 is fixed
   ASCII; the OSCAR packer right-pads it with spaces on the wire. An empty
   first byte in the snapshot denotes an absent data element. */
/* Contract: Snapshot a correlation element using the bounded getter. Preserve exact
 * decimal width or fixed ASCII padding as appropriate; missing field remains
 * absent.
 */
static bool rememberField(Iso8583* iso, uint16_t field, char* out,
                          size_t capacity, bool numeric) {
    IsoStatus_t status = iso->getStr(field, out, capacity);
    if (status == ISO_ERR_FIELD_NOT_EXIST) {
        return true;
    }
    if (status != ISO_OK) {
        return false;
    }
    size_t width = capacity - 1u;
    size_t length = strlen(out);
    if (numeric) {
        return length == width && digits(out, width);
    }
    memset(out + length, ' ', width - length);
    out[width] = '\0';
    return true;
}

/* Contract: Capture the expected response route and correlation strings from the
 * successful built message. Store no raw payload or transaction pointer;
 * replace the single outstanding snapshot only on success.
 */
Error_t isoRememberRequest(Mti_t mti, PrCode_t prcode, Iso8583* iso) {
    RequestContext next = {0};
    char requestMti[5];
    isoForgetRequest();
    if (!iso || !isoFormatFixedDecimal((uint64_t)mti, requestMti, 5, 4) ||
        strcmp(requestMti, iso->getMTI()) != 0 ||
        !expectedResponseMti(mti, next.expectedMti) ||
        !rememberField(iso, ELEMENT_PROCESSING_CODE, next.processCode,
                       sizeof next.processCode, true) ||
        !rememberField(iso, ELEMENT_STAN, next.stan,
                       sizeof next.stan, true) ||
        !rememberField(iso, ELEMENT_TERMINAL_ID, next.terminalId,
                       sizeof next.terminalId, false)) {
        LOG_ISO("%s: request context capture failed, rc=%d", __func__, (int)ERR_NOK);
        return ERR_NOK;
    }
    next.mti = mti;
    next.prcode = prcode;
    next.valid = true;
    pending = next;
    return ERR_OK;
}

/* STAN is mandatory in the response if it was sent. DE3 and DE41 are
   optional echoes, but any returned value must match the sent value when
   the original request contained that element. */
/* Contract: Compare a returned correlation element against the saved request value under
 * the confirmed optional/required echo rules. This is not message
 * authentication.
 */
static bool matchField(Iso8583* iso, uint16_t field, const char* expected,
                       size_t capacity, bool required) {
    char actual[9];
    if (!expected[0]) {
        return true;
    }
    if (capacity > sizeof actual) {
        return false;
    }
    IsoStatus_t status = iso->getStr(field, actual, capacity);
    if (status == ISO_ERR_FIELD_NOT_EXIST) {
        return !required;
    }
    return status == ISO_OK && strcmp(actual, expected) == 0;
}

/* Optional numeric identifiers. Fixed ASCII fields may be right-padded
   by the host. A present value must contain at least one decimal digit;
   reject overflow, invalid content and failed reads rather than treating
   them as an absent or zero identifier. */
/* Contract: Read an optional numeric identifier with checked overflow and existing
 * fixed-field padding rules. Missing field means zero; malformed present data
 * fails locally.
 */
static bool optionalNumber(Iso8583* iso, uint16_t field, uint64_t max,
                           uint64_t* value) {
    char text[13]; /* DE37 is 12 characters; DE38 is 6. */
    *value = 0;
    IsoStatus_t status = iso->getStr(field, text, sizeof text);
    if (status == ISO_ERR_FIELD_NOT_EXIST) {
        return true;
    }
    if (status != ISO_OK) {
        return false;
    }
    size_t end = strlen(text);
    while (end && text[end - 1u] == ' ')
        --end;
    if (!end) {
        return false;
    }
    uint64_t number = 0;
    for (size_t i = 0; i < end; ++i) {
        if (text[i] < '0' || text[i] > '9') {
            return false;
        }
        uint64_t digit = (uint64_t)(text[i] - '0');
        if (digit > max || number > (max - digit) / 10u) {
            return false;
        }
        number = number * 10u + digit;
    }
    *value = number;
    return true;
}

/* Contract: Validate route, bounded receive span, correlation and common response
 * fields. Keep the host response code separate from local status; consume a
 * valid response context once and run the route callback only under the
 * existing policy.
 */
Error_t isoParseEx(Mti_t mti, PrCode_t prcode, TxnData* txn, ByteArray* buf,
                   IsoResponseResult* result) {
    Iso8583* iso = iso8583();
    Error_t error = ERR_NOK;
    uint64_t rrn, trace;
    char code[3];
    if (result)
        *result = (IsoResponseResult){false, ISO_RESPONSE_CODE_UNAVAILABLE};
    if (txn) {
        txn->core.respCode = ISO_RESPONSE_CODE_UNAVAILABLE;
        txn->core.rrn = 0;
        txn->core.trace = 0;
    }
    if (!txn || !buf || !result) {
        LOG_ISO("%s: missing response argument, rc=%d", __func__, (int)ERR_NULL_PARAMETER);
        error = ERR_NULL_PARAMETER;
        goto fail;
    }
    const IsoTransaction* route = isoFindTransaction(mti, prcode);
    if (!route || !route->parser || !pending.valid ||
        pending.mti != mti || pending.prcode != prcode || !buf->data ||
        buf->len > buf->capacity || (uint32_t)(size_t)buf->len != buf->len) {
        LOG_ISO("%s: response context or buffer invalid, rc=%d", __func__, (int)ERR_NOK);
        goto fail;
    }
    if (iso->parse(buf->data, (size_t)buf->len) != ISO_OK) {
        LOG_ISO("%s: frame parse failed, rc=%d", __func__, (int)ERR_NOK);
        goto fail;
    }
    if (strcmp(iso->getMTI(), pending.expectedMti) != 0 ||
        !matchField(iso, ELEMENT_STAN, pending.stan, sizeof pending.stan, true) ||
        !matchField(iso, ELEMENT_PROCESSING_CODE, pending.processCode,
                    sizeof pending.processCode, false) ||
        !matchField(iso, ELEMENT_TERMINAL_ID, pending.terminalId,
                    sizeof pending.terminalId, false)) {
        LOG_ISO("ISO Parser: response correlation failed");
        goto fail;
    }
    /* Correlation is not message authentication. The previous application
       did not enable the MAC check; no new MAC/PED behavior is introduced. */
    if (iso->getStr(ELEMENT_RESPONSE_CODE, code, sizeof code) != ISO_OK ||
        !digits(code, 2)) {
        LOG_ISO("%s: response code format invalid, rc=%d", __func__, (int)ERR_NOK);
        goto fail;
    }

    const RespCode_t hostCode = (RespCode_t)((code[0] - '0') * 10 + code[1] - '0');
    result->responseCodeValid = true;
    result->responseCode = hostCode;
    /* Only a correlated response with a valid DE39 consumes the context.
       Do not dispatch the same response twice, including after a callback
       error. Retain the host code separately for the caller's recovery. */
    isoForgetRequest();
    LOG_ISO("Parser: txn responce code = %d", (int)hostCode);
    if (!optionalNumber(iso, ELEMENT_RETRIEVAL_REFERENCE_NUMBER, UINT64_MAX, &rrn)) {
        LOG_ERROR("Iso Parser: error in converting rrn to llu");
        goto fail;
    }
    if (!optionalNumber(iso, ELEMENT_AUTH_ID_RESPONSE, UINT32_MAX, &trace)) {
        LOG_ISO("%s: common response authorization reference invalid, rc=%d", __func__, (int)ERR_NOK);
        goto fail;
    }
    txn->core.rrn = rrn;
    txn->core.trace = (uint32_t)trace;
    LOG_ISO("Iso Parser: txn rrn = %llu", (unsigned long long)rrn);
    LOG_ISO("Iso Parser: txn trace = %lu", (unsigned long)trace);
    /* Nonzero host codes include declines, PIN-required and other host
       statuses. Preserve the legacy policy of dispatching only code 00. */
    if (hostCode == RESP_CODE_SUCESS) {
        error = route->parser(txn, buf);
        if (error != ERR_OK) {
            LOG_ISO("%s: transaction response parser failed, rc=%d", __func__, (int)error);
            goto fail;
        }
    }
    txn->core.respCode = hostCode;
    return ERR_OK;

fail:
    /* Do not leave an old response or advertise successful local completion.
       Transaction callbacks may have application/SDK side effects; those
       cannot be undone by this message-layer cleanup. */
    if (txn)
        txn->core.respCode = ISO_RESPONSE_CODE_UNAVAILABLE;
    iso->reset();
    LOG_ISO("%s: response processing failed, rc=%d", __func__, (int)error);
    return error;
}

/* Contract: Legacy ABI adapter over isoParseEx. Return the actual host code only on
 * local success, otherwise the existing unsigned legacy error representation.
 * Never trace its returned host code as a local status.
 */
RespCode_t isoParse(Mti_t mti, PrCode_t prcode, TxnData* txn, ByteArray* buf) {
    IsoResponseResult result;
    Error_t error = isoParseEx(mti, prcode, txn, buf, &result);
    if (error == ERR_OK) {
        return result.responseCode;
    }
    if (!txn || !buf) {
        return (RespCode_t)ERR_NULL_PARAMETER;
    }
    return (RespCode_t)ERR_NOK;
}
