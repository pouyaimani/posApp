#ifndef ISO_HELPER_H_
#define ISO_HELPER_H_

#include "iso8583.h"
#include "txn.h"
#include "error.h"
#include <stddef.h>

typedef int8_t (*FeildSetter)(TxnData* txn, void* userData);
typedef int8_t (*FeildGetter)(TxnData* txn);

typedef struct {
    uint8_t     feild;
    FeildSetter set;
    FeildGetter get;
} IsoFeildsFunc;

/* Validate the full LTV payload before applying supported updates. */
Error_t decodeMerchantDesc(const char* buffer, size_t size, TxnData* txn);
/* Read and decode DE48 directly from the current ISO message. */
Error_t isoDecodeMerchantField(TxnData* txn, bool optional);

Error_t setMti(uint16_t mti);

/* Compact table containing registered field callbacks only.
   Iterate isoHelperCount entries, not ISO_MAX_FIELDS. */
extern const IsoFeildsFunc isoHelper[];
extern const size_t isoHelperCount;

#endif