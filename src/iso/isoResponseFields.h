#ifndef ISO_RESPONSE_FIELDS_H_
#define ISO_RESPONSE_FIELDS_H_

#include "iso8583.h"
#include "error.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* The current host profile places available/ledger in the first two
   20-character DE54 records. DE4 fallback has no ledger amount. */
typedef struct {
    uint64_t available;
    uint64_t ledger;
    bool fromAdditionalAmounts;
} IsoBalanceAmounts;

/* On failure the output is unchanged. No writes to transaction state. */
Error_t isoReadBalanceAmounts(Iso8583* iso, IsoBalanceAmounts* out);

/* Decimal parser for an exact, nonempty span. On failure *out is unchanged. */
bool isoReadDecimal(const char* text, size_t length, uint64_t* out);

/* Decode a valid, even-length ASCII hex span into a NUL-terminated string.
   Reject embedded NUL or a value that does not fit including its terminator.
   On failure out is unchanged. Inputs and output may not overlap. */
bool isoReadHexText(const char* hex, size_t length, char* out, size_t capacity);

/* Specialization of convertStrNoNumber(source,len,0,4,5,dest) using the
   exact supplied column-4 mapping. Unknown bytes are ignored. Uses an
   explicit destination capacity; on failure a usable destination is empty.
   Input/output may not overlap. */
bool isoConvertMerchantName(const char* source, size_t length,
                            char* out, size_t capacity);

#endif
