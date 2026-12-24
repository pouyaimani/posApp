#ifndef ISO_REQUEST_CONTEXT_H_
#define ISO_REQUEST_CONTEXT_H_
#include "isoHandler.h"

/* Internal builder/response contract. Snapshot fields of the successfully
   packed request, before iso8583()->parse resets its singleton message. */
Error_t isoRememberRequest(Mti_t mti, PrCode_t prcode, Iso8583* iso);
#endif
