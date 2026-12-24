#include "isoPrivateData.h"

#include <stdio.h>
#include <string.h>

/* The legacy operator code buffer was four bytes including NUL. Keep the
   same decimal representation, but reject values that would truncate. */
static LtvError_t formatChargeCode(const IsoPrivateDataRequest* request,
                                    char* code, size_t capacity) {
    int written;

    if (request->operatorCode > 999u)
        return LTV_ERR_INVALID_LENGTH;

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
        return LTV_ERR_BUFFER_TOO_SMALL;
    return LTV_OK;
}

LtvError_t isoBuildPrivateData(const IsoPrivateDataRequest* request,
                               char* out, size_t capacity,
                               size_t* encodedLen) {
    char code[32];
    LtvError_t status;
    size_t written = 0;

    if (!encodedLen)
        return LTV_ERR_INVALID_PARAM;
    *encodedLen = 0;
    if (!out || capacity == 0u)
        return LTV_ERR_INVALID_PARAM;
    out[0] = 0;
    if (!request || !request->serial || !request->version)
        return LTV_ERR_INVALID_PARAM;

    switch (request->kind) {
    case ISO_PRIVATE_COMMON:
        status = setCommonLtv(request->serial, request->version, 0,
                              out, capacity, &written);
        break;
    case ISO_PRIVATE_VOUCHER:
    case ISO_PRIVATE_TOPUP:
        status = formatChargeCode(request, code, sizeof(code));
        if (status != LTV_OK)
            return status;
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
        return LTV_ERR_INVALID_PARAM;
    }

    if (status != LTV_OK) {
        out[0] = 0;
        return status;
    }

    /* The supplied LTV encoder reports the hex-character count excluding
       NUL. Check that the full output is present before it is stored. */
    if (written == 0u || written >= capacity || written % 2u != 0u ||
        out[written] != '\0' || memchr(out, '\0', written) != NULL) {
        out[0] = 0;
        return LTV_ERR_INVALID_LENGTH;
    }

    *encodedLen = written;
    return LTV_OK;
}
