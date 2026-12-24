#ifndef ISO_PRIVATE_DATA_H_
#define ISO_PRIVATE_DATA_H_

#include <stdint.h>
#include <stddef.h>
#include "utility/ltv.h"

typedef enum {
    ISO_PRIVATE_COMMON,
    ISO_PRIVATE_VOUCHER,
    ISO_PRIVATE_TOPUP,
    ISO_PRIVATE_BILL
} IsoPrivateDataKind;

/* All referenced source strings must be valid NUL-terminated strings. */
typedef struct {
    IsoPrivateDataKind kind;
    const char* serial;
    const char* version;
    uintmax_t operatorCode;
    uint64_t amount;
    const char* phone;
    const char* billId;
    const char* paymentId;
} IsoPrivateDataRequest;

/* Existing LTV format and language convention. On failure, *encodedLen is
   zero and a usable destination becomes an empty string. */
LtvError_t isoBuildPrivateData(const IsoPrivateDataRequest* request,
                               char* out, size_t capacity,
                               size_t* encodedLen);

#endif
