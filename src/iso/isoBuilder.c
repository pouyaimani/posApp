/* Application trace revision (diagnostics only): Request orchestration: route/field preflight, setters, complete pack, then
 * request-correlation snapshot. Every rejected build clears output length and
 * message state.
 * Failure diagnostics use the existing ISO8583 logger category.
 */
/* Transaction request construction. Kept separate from the SDK-dependent
   response parsers so the builder lifecycle can be tested independently. */
#include "isoHandler.h"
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
    for (size_t i = 0; i < isoHelperCount; ++i) {
        if (isoHelper[i].feild == field) {
            return &isoHelper[i];
        }
    }
    return NULL;
}

/* Validate all registrations before invoking any callback. The bitmap is
   used only to detect repeats, never to change the requested field order. */
/* Contract: Check the requested field list and registered setters before invoking any
 * callback. Detect duplicates without modifying the list or reordering fields.
 */
static Error_t validateFields(const uint8_t* fields, uint16_t fieldsCnt) {
    uint8_t seen[(ISO_MAX_FIELDS + 7u) / 8u] = {0};

    if ((fieldsCnt != 0u && !fields) ||
        fieldsCnt > ISO_MAX_FIELDS - 1u ||
        (size_t)fieldsCnt > isoHelperCount) {
        LOG_ISO("%s: invalid requested field list, rc=%d", __func__, (int)ERR_NOK);
        return ERR_NOK;
    }

    for (size_t i = 0; i < fieldsCnt; ++i) {
        const uint8_t field = fields[i];

        if (field < 2u || field > ISO_MAX_FIELDS) {
            LOG_ISO("ISO Builder: unsupported field=%u", (unsigned)field);
            return ERR_NOK;
        }

        unsigned int bit = (unsigned int)field - 1u;
        uint8_t mask = (uint8_t)(1u << (bit % 8u));

        if ((seen[bit / 8u] & mask) != 0u) {
            LOG_ISO("ISO Builder: repeated field=%u", (unsigned)field);
            return ERR_NOK;
        }
        seen[bit / 8u] |= mask;

        const IsoFeildsFunc* entry = findField(field);
        if (!entry) {
            LOG_ISO("ISO Builder: unsupported field=%u", (unsigned)field);
            return ERR_NOK;
        }
        if (!entry->set) {
            LOG_ISO("ISO Builder: setter unavailable field=%u",
                    (unsigned)field);
            return ERR_NOK;
        }
    }

    return ERR_OK;
}

/* Contract: Use the configured transport header and the actual ByteArray capacity to
 * pack a complete frame. A successful result publishes only the exact written
 * length.
 */
static Error_t isoPack(Iso8583* iso, ByteArray* buf) {
    size_t capacity, packedLen = 0;
    IsoHeaderData_t hd;
    IsoStatus_t ret;

    if (!buf) {
        LOG_ISO("%s: missing transport buffer, rc=%d", __func__, (int)ERR_NOK);
        return ERR_NOK;
    }
    buf->len = 0;
    if (!buf->data || !settings()) {
        LOG_ISO("%s: transport buffer or settings unavailable, rc=%d", __func__, (int)ERR_NOK);
        return ERR_NOK;
    }
    capacity = (size_t)buf->capacity;
    if ((uint32_t)capacity != buf->capacity) {
        LOG_ISO("%s: invalid transport capacity, rc=%d", __func__, (int)ERR_NOK);
        return ERR_NOK;
    }

    hd = (IsoHeaderData_t){.nii = settings()->server.mainServerNii};
    ret = iso->packFrame(buf->data, capacity, &packedLen, &hd);
    if (ret != ISO_OK) {
        LOG_ISO("%s: frame packing failed, rc=%d", __func__, (int)ret);
        return ERR_NOK;
    }

    /* The wrapper guarantees packedLen <= the supplied uint32_t capacity. */
    buf->len = (uint32_t)packedLen;
    return ERR_OK;
}

/* Contract: Build one request using the registered route and field callbacks. Clear
 * prior state and output length first; on any failure reset the message.
 * Snapshot correlation metadata only after complete packing.
 */
Error_t isoBuild(Mti_t mti, PrCode_t prcode, const uint8_t* fields,
                 uint16_t fieldsCnt, TxnData* txn, ByteArray* buf,
                 void* userData) {
    const IsoTransaction* itxn;
    Error_t result = ERR_NOK;
    Iso8583* iso;

    isoForgetRequest();
    if (buf)
        buf->len = 0;
    iso = iso8583();
    if (!iso) {
        LOG_ISO("%s: ISO instance unavailable, rc=%d", __func__, (int)ERR_NOK);
        return ERR_NOK;
    }

    /* A new build never inherits data from an earlier request or response. */
    iso->reset();

    if (!txn || !buf || !buf->data ||
        buf->capacity <= ISO_FRAME_HEADER_SIZE ||
        (uint32_t)(size_t)buf->capacity != buf->capacity ||
        (uintmax_t)mti > 9999u ||
        (fieldsCnt != 0u && !fields) || !settings()) {
        LOG_ISO("ISO Builder: invalid arguments");
        goto fail;
    }

    if (txn->core.txnType == TXN_KAHROBA_PURCHASE && !userData) {
        LOG_ISO("ISO Builder: Kahroba context missing");
        goto fail;
    }

    LOG_ISO("ISO Builder: MTI=%u PRCode=%u fieldCount=%u", (unsigned)mti,
            (unsigned)prcode, (unsigned)fieldsCnt);

    itxn = isoFindTransaction(mti, prcode);
    if (!itxn || validateFields(fields, fieldsCnt) != ERR_OK) {
        LOG_ISO("%s: request route or field list invalid, rc=%d", __func__, (int)ERR_NOK);
        goto fail;
    }

    Error_t mtiResult = setMti((uint16_t)mti);
    if (mtiResult != ERR_OK) {
        LOG_ISO("%s: MTI setup failed, rc=%d", __func__, (int)mtiResult);
        result = mtiResult;
        goto fail;
    }

    /* Execute in caller-supplied order. Prevalidation has already checked
       the immutable list and its registrations. */
    for (size_t i = 0; i < fieldsCnt; ++i) {
        const IsoFeildsFunc* entry = findField(fields[i]);
        if (!entry || !entry->set) {
            LOG_ISO("%s: field registration invalid, rc=%d", __func__, (int)ERR_NOK);
            goto fail;
        }

        int8_t fieldResult = entry->set(txn, userData);
        if (fieldResult != ERR_OK) {
            LOG_ERROR("ISO Builder: field=%u failed, rc=%d",
                      (unsigned)fields[i], (int)fieldResult);
            result = (Error_t)fieldResult;
            goto fail;
        }
    }

    if (itxn->builder) {
        Error_t builderResult = itxn->builder(txn, buf);
        if (builderResult != ERR_OK) {
            LOG_ISO("%s: transaction builder failed, rc=%d", __func__, (int)builderResult);
            result = builderResult;
            goto fail;
        }
    }

    result = isoPack(iso, buf);
    LOG_ISO("ISO Builder: pack result=%d length=%lu", (int)result,
            (unsigned long)buf->len);
    if (result == ERR_OK) {
        result = isoRememberRequest(mti, prcode, iso);
        if (result == ERR_OK) {
            return ERR_OK;
        }
        LOG_ISO("ISO Builder: response context capture failed");
    }

fail:
    /* This includes preflight, field, template and final packing failures.
       Packed data can be partial; len==0 means it must never be sent. */
    iso->reset();
    if (buf)
        buf->len = 0;
    LOG_ISO("%s: request build failed, rc=%d", __func__, (int)result);
    return result;
}
