#ifndef ISO_HANDLER_H_
#define ISO_HANDLER_H_

#include "iso/iso8583.h"
#include "common.h"
#include "byteArray.h"
#include "txn.h"
#include "error.h"

/* Build one request. The field list must remain unchanged during the call.
   On failure the output length is zero and the ISO message is reset. */
Error_t isoBuild(Mti_t mti, PrCode_t prcode, const uint8_t* fields,
                 uint16_t fieldsCnt, TxnData* txn, ByteArray* buf,
                 void* userData);
RespCode_t isoParse(Mti_t mti, PrCode_t prcode, TxnData* txn, ByteArray* buf);

typedef Error_t (*TxnIsoBuilder)(TxnData* txn, ByteArray*);
typedef Error_t (*TxnIsoParser)(TxnData* txn, ByteArray*);

typedef struct {
    Mti_t         mti;
    PrCode_t      prcode;
    TxnIsoBuilder builder;
    TxnIsoParser  parser;
} IsoTransaction;

/* A read-only template or NULL for an unsupported route. */
const IsoTransaction* isoFindTransaction(Mti_t mti, PrCode_t prcode);

#endif