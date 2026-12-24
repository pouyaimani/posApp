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
/* Local failure is outside the two-decimal-digit host-code domain. */
#define ISO_RESPONSE_CODE_UNAVAILABLE ((RespCode_t)UINT16_MAX)

typedef struct {
    /* A correlated, structurally valid DE39 was received. This is not a
       MAC/authentication result or confirmation of local completion. */
    bool responseCodeValid;
    RespCode_t responseCode;
} IsoResponseResult;

/* Returns ERR_OK for a valid host response, including a decline. A local
   failure returns Error_t and never masquerades as a host response code.
   result must not alias txn, buf or the receive span. */
Error_t isoParseEx(Mti_t mti, PrCode_t prcode, TxnData* txn, ByteArray* buf,
                   IsoResponseResult* result);
/* Compatibility: returns host code on success, otherwise legacy unsigned
   ERR_NOK or ERR_NULL_PARAMETER. Prefer isoParseEx in transaction flows. */
RespCode_t isoParse(Mti_t mti, PrCode_t prcode, TxnData* txn, ByteArray* buf);
/* Discard the outstanding expectation after the flow abandons a request.
   Does not perform a reversal or change application transaction status. */
void isoForgetRequest(void);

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