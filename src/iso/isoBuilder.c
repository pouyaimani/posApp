/* Application trace revision (diagnostics only): Request orchestration: route/field preflight, setters, complete pack, then
 * request-correlation snapshot. Every rejected build clears output length and
 * message state.
 * Define ISO8583_TRACE_ENABLED=1 for metadata-only control-flow tracing.
 */
/* Transaction request construction. Kept separate from the SDK-dependent
   response parsers so the builder lifecycle can be tested independently. */
#include "isoHandler.h"
#include "isoTrace.h"
#include "isoRequestContext.h"
#include "isoHelper.h"
#include "settings/settings.h"
#include "logger.h"

#include <stdint.h>
#include <stddef.h>

/* The registered field table is compact. Do not rely on field index as an
   array index or on a particular sort order. */
/* Contract: Look up a registered field descriptor from the compact immutable table.
 * Return NULL if the requested element is unsupported; the result is borrowed.
 */
static const IsoFeildsFunc* findField(uint8_t field) {
    ISO_TRACE_ENTER();
    for (size_t i = 0; i < isoHelperCount; ++i) {
        if (isoHelper[i].feild == field)
            ISO_TRACE_RETURN(const IsoFeildsFunc*, (&isoHelper[i]));
    }
    ISO_TRACE_RETURN(const IsoFeildsFunc*, (NULL));
}

/* Validate all registrations before invoking any callback. The bitmap is
   used only to detect repeats, never to change the requested field order. */
/* Contract: Check the requested field list and registered setters before invoking any
 * callback. Detect duplicates without modifying the list or reordering fields.
 */
static Error_t validateFields(const uint8_t* fields, uint16_t fieldsCnt) {
    ISO_TRACE_ENTER();
    uint8_t seen[(ISO_MAX_FIELDS + 7u) / 8u] = {0};

    if ((fieldsCnt != 0u && !fields) ||
        fieldsCnt > ISO_MAX_FIELDS - 1u ||
        (size_t)fieldsCnt > isoHelperCount)
        ISO_TRACE_RETURN_STATUS(Error_t, (ERR_NOK));

    for (size_t i = 0; i < fieldsCnt; ++i) {
        const uint8_t field = fields[i];

        if (field < 2u || field > ISO_MAX_FIELDS) {
            LOG_ISO("ISO Builder: unsupported field=%u", (unsigned)field);
            ISO_TRACE_RETURN_STATUS(Error_t, (ERR_NOK));
        }

        unsigned int bit = (unsigned int)field - 1u;
        uint8_t mask = (uint8_t)(1u << (bit % 8u));

        if ((seen[bit / 8u] & mask) != 0u) {
            LOG_ISO("ISO Builder: repeated field=%u", (unsigned)field);
            ISO_TRACE_RETURN_STATUS(Error_t, (ERR_NOK));
        }
        seen[bit / 8u] |= mask;

        const IsoFeildsFunc* entry = findField(field);
        if (!entry) {
            LOG_ISO("ISO Builder: unsupported field=%u", (unsigned)field);
            ISO_TRACE_RETURN_STATUS(Error_t, (ERR_NOK));
        }
        if (!entry->set) {
            LOG_ISO("ISO Builder: setter unavailable field=%u",
                    (unsigned)field);
            ISO_TRACE_RETURN_STATUS(Error_t, (ERR_NOK));
        }
    }

    ISO_TRACE_RETURN_STATUS(Error_t, (ERR_OK));
}

/* Contract: Use the configured transport header and the actual ByteArray capacity to
 * pack a complete frame. A successful result publishes only the exact written
 * length.
 */
static Error_t isoPack(Iso8583* iso, ByteArray* buf) {
    ISO_TRACE_ENTER();
    size_t capacity, packedLen = 0;
    IsoHeaderData_t hd;
    IsoStatus_t ret;

    if (!buf)
        ISO_TRACE_RETURN_STATUS(Error_t, (ERR_NOK));
    buf->len = 0;
    if (!buf->data || !settings())
        ISO_TRACE_RETURN_STATUS(Error_t, (ERR_NOK));
    capacity = (size_t)buf->capacity;
    if ((uint32_t)capacity != buf->capacity)
        ISO_TRACE_RETURN_STATUS(Error_t, (ERR_NOK));

    hd = (IsoHeaderData_t){.nii = settings()->server.mainServerNii};
    ret = iso->packFrame(buf->data, capacity, &packedLen, &hd);
    if (ret != ISO_OK)
        ISO_TRACE_RETURN_STATUS(Error_t, (ERR_NOK));

    /* The wrapper guarantees packedLen <= the supplied uint32_t capacity. */
    buf->len = (uint32_t)packedLen;
    ISO_TRACE_RETURN_STATUS(Error_t, (ERR_OK));
}

/* Contract: Build one request using the registered route and field callbacks. Clear
 * prior state and output length first; on any failure reset the message.
 * Snapshot correlation metadata only after complete packing.
 */
Error_t isoBuild(Mti_t mti, PrCode_t prcode, const uint8_t* fields,
                 uint16_t fieldsCnt, TxnData* txn, ByteArray* buf,
                 void* userData) {
    ISO_TRACE_ENTER();
    const IsoTransaction* itxn;
    Error_t result = ERR_NOK;
    Iso8583* iso;

    isoForgetRequest();
    if (buf)
        buf->len = 0;
    iso = iso8583();
    if (!iso)
        ISO_TRACE_RETURN_STATUS(Error_t, (ERR_NOK));

    /* A new build never inherits data from an earlier request or response. */
    iso->reset();
    ISO_TRACE_POINT("build-state-reset");

    if (!txn || !buf || !buf->data ||
        buf->capacity <= ISO_FRAME_HEADER_SIZE ||
        (uint32_t)(size_t)buf->capacity != buf->capacity ||
        (uintmax_t)mti > 9999u ||
        (fieldsCnt != 0u && !fields) || !settings()) {
        ISO_TRACE_POINT("build-preflight-invalid");
        LOG_ISO("ISO Builder: invalid arguments");
        goto fail;
    }

    if (txn->core.txnType == TXN_KAHROBA_PURCHASE && !userData) {
        ISO_TRACE_POINT("build-context-missing");
        LOG_ISO("ISO Builder: Kahroba context missing");
        goto fail;
    }

    LOG_ISO("ISO Builder: MTI=%u PRCode=%u fieldCount=%u", (unsigned)mti,
            (unsigned)prcode, (unsigned)fieldsCnt);

    itxn = isoFindTransaction(mti, prcode);
    if (!itxn || validateFields(fields, fieldsCnt) != ERR_OK) {
        ISO_TRACE_POINT("route-or-field-validation-failed");
        goto fail;
    }

    ISO_TRACE_POINT("route-and-fields-validated");
    Error_t mtiResult = setMti((uint16_t)mti);
    if (mtiResult != ERR_OK) {
        ISO_TRACE_POINT("mti-set-failed");
        result = mtiResult;
        goto fail;
    }

    ISO_TRACE_POINT("mti-configured");
    /* Execute in caller-supplied order. Prevalidation has already checked
       the immutable list and its registrations. */
    for (size_t i = 0; i < fieldsCnt; ++i) {
        const IsoFeildsFunc* entry = findField(fields[i]);
        if (!entry || !entry->set) {
            ISO_TRACE_POINT("field-registration-invalid");
            goto fail;
        }

        int8_t fieldResult = entry->set(txn, userData);
        if (fieldResult != ERR_OK) {
            ISO_TRACE_POINT("field-setter-failed");
            LOG_ERROR("ISO Builder: field=%u failed, rc=%d",
                      (unsigned)fields[i], (int)fieldResult);
            result = (Error_t)fieldResult;
            goto fail;
        }
    }

    ISO_TRACE_POINT("field-setters-complete");
    if (itxn->builder) {
        ISO_TRACE_POINT("route-builder-start");
        Error_t builderResult = itxn->builder(txn, buf);
        if (builderResult != ERR_OK) {
            ISO_TRACE_POINT("route-builder-failed");
            result = builderResult;
            goto fail;
        }
    }

    ISO_TRACE_POINT("request-content-complete");
    result = isoPack(iso, buf);
    LOG_ISO("ISO Builder: pack result=%d length=%lu", (int)result,
            (unsigned long)buf->len);
    if (result == ERR_OK) {
        ISO_TRACE_POINT("frame-packed");
        result = isoRememberRequest(mti, prcode, iso);
        if (result == ERR_OK) {
            ISO_TRACE_POINT("request-context-saved");
            ISO_TRACE_RETURN_STATUS(Error_t, (ERR_OK));
        }
        ISO_TRACE_POINT("request-context-capture-failed");
        LOG_ISO("ISO Builder: response context capture failed");
    } else {
        ISO_TRACE_POINT("frame-pack-failed");
    }

fail:
    ISO_TRACE_POINT("build-cleanup");
    /* This includes preflight, field, template and final packing failures.
       Packed data can be partial; len==0 means it must never be sent. */
    iso->reset();
    if (buf)
        buf->len = 0;
    ISO_TRACE_RETURN_STATUS(Error_t, (result));
}
