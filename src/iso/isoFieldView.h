#ifndef ISO_FIELD_VIEW_H_
#define ISO_FIELD_VIEW_H_
#include "iso8583.h"

/* Internal read-only view into a stored field. No allocation or copy.
   Not necessarily NUL-terminated. Consume synchronously before any ISO
   mutation, reset, init, destroy, parse, or reentrant/concurrent call.
   Never retain, write through, free, or transfer ownership of data. */
typedef struct {
    const uint8_t* data;
    size_t length;
} IsoFieldView;

/* On failure a non-NULL view is cleared. The view and its storage must
   not alias the ISO object or its fields. */
IsoStatus_t isoGetFieldView(const Iso8583* iso, uint16_t field, IsoFieldView* view);
#endif
