/* Application trace revision (diagnostics only): Outbound private-data encoding using the supplied LTV utility. Exact output
 * length/status is the contract with the field setter.
 * Define ISO8583_TRACE_ENABLED=1 for metadata-only control-flow tracing.
 */
#include "isoPrivateData.h"
#include "isoTrace.h"

#include <stdio.h>
#include <string.h>

/* The legacy operator code buffer was four bytes including NUL. Keep the
   same decimal representation, but reject values that would truncate. */
/* Contract: Construct the existing voucher/top-up operator representation with checked
 * output width. Reject invalid lengths; keep the host-specific amount encoding
 * convention unchanged.
 */
static LtvError_t formatChargeCode(const IsoPrivateDataRequest* request,
                                    char* code, size_t capacity) {
    ISO_TRACE_ENTER();
    int written;

    if (request->operatorCode > 999u)
        ISO_TRACE_RETURN_STATUS(LtvError_t, (LTV_ERR_INVALID_LENGTH));

    if (request->kind == ISO_PRIVATE_VOUCHER) {
        uint64_t amount = request->amount;
        unsigned int zeros = 0;
        while (amount != 0u && amount % 10u == 0u) {
            ++zeros;
            amount /= 10u;
        }
        written = snprintf(code, capacity, "%u%u%llu",
                           (unsigned int)request->operatorCode, zeros,
                           (unsigned long long)amount);
    } else {
        /* Same operator digits followed by a zero for topup. */
        written = snprintf(code, capacity, "%u0",
                           (unsigned int)request->operatorCode);
    }

    if (written < 0 || (size_t)written >= capacity)
        ISO_TRACE_RETURN_STATUS(LtvError_t, (LTV_ERR_BUFFER_TOO_SMALL));
    ISO_TRACE_RETURN_STATUS(LtvError_t, (LTV_OK));
}

/* Contract: Dispatch to the supplied LTV encoder for the selected operation. Require its
 * success and exact terminated length before publishing output length; reset
 * length on failure.
 */
LtvError_t isoBuildPrivateData(const IsoPrivateDataRequest* request,
                               char* out, size_t capacity,
                               size_t* encodedLen) {
    ISO_TRACE_ENTER();
    char code[32];
    LtvError_t status;
    size_t written = 0;

    if (!encodedLen)
        ISO_TRACE_RETURN_STATUS(LtvError_t, (LTV_ERR_INVALID_PARAM));
    *encodedLen = 0;
    if (!out || capacity == 0u)
        ISO_TRACE_RETURN_STATUS(LtvError_t, (LTV_ERR_INVALID_PARAM));
    out[0] = 0;
    if (!request || !request->serial || !request->version)
        ISO_TRACE_RETURN_STATUS(LtvError_t, (LTV_ERR_INVALID_PARAM));

    ISO_TRACE_POINT("private-data-input-validated");
    switch (request->kind) {
    case ISO_PRIVATE_COMMON:
        status = setCommonLtv(request->serial, request->version, 0,
                              out, capacity, &written);
        break;
    case ISO_PRIVATE_VOUCHER:
    case ISO_PRIVATE_TOPUP:
        status = formatChargeCode(request, code, sizeof(code));
        if (status != LTV_OK)
            ISO_TRACE_RETURN_STATUS(LtvError_t, (status));
        if (request->kind == ISO_PRIVATE_VOUCHER) {
            status = setVoucherLtv(request->serial, request->version, 0,
                                   code, out, capacity, &written);
        } else {
            status = setTopupLtv(request->serial, request->version, 0,
                                 code, request->phone, out, capacity, &written);
        }
        break;
    case ISO_PRIVATE_BILL:
        status = setBillLtv(request->serial, request->version, 0,
                            request->billId, request->paymentId,
                            out, capacity, &written);
        break;
    default:
        ISO_TRACE_RETURN_STATUS(LtvError_t, (LTV_ERR_INVALID_PARAM));
    }

    if (status != LTV_OK) {
        out[0] = 0;
        ISO_TRACE_RETURN_STATUS(LtvError_t, (status));
    }

    ISO_TRACE_POINT("private-data-encoded");
    /* The supplied LTV encoder reports the hex-character count excluding
       NUL. Check that the full output is present before it is stored. */
    if (written == 0u || written >= capacity || written % 2u != 0u ||
        out[written] != '\0' || memchr(out, '\0', written) != NULL) {
        out[0] = 0;
        ISO_TRACE_RETURN_STATUS(LtvError_t, (LTV_ERR_INVALID_LENGTH));
    }

    *encodedLen = written;
    ISO_TRACE_RETURN_STATUS(LtvError_t, (LTV_OK));
}
