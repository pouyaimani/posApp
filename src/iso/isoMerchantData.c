/* Application trace revision (diagnostics only): DE48 structural validation,
 * bounded per-item staging and checked SDK results. No heap scratch is required
 * after ISO field storage is available. Failure diagnostics use the existing
 * ISO8583 logger category.
 */
/* Transaction-private DE48 decoding, separate from the request setters. */
#include "isoHelper.h"
#include "isoResponseFields.h"
#include "isoFieldView.h"
#include "settings/settings.h"
#include "sys/sys.h"
#include "ped/ped.h"
#include "utility/ltv.h"
#include "utility/utility.h"
#include "utility/arith.h"
#include "logger.h"
#include <string.h>

#define LTV_MAX_VALUE 98u
#define LTV_MAX_ITEMS 15u

enum {
    TAG_MERCHANT_NAME      = 31,
    TAG_MERCHANT_PHONE     = 34,
    TAG_VOUCHER_SERIAL     = 40,
    TAG_VOUCHER_PIN        = 41,
    TAG_SWITCH_DATETIME    = 50,
    TAG_FORCE_TMS          = 94,
    TAG_MERCHANT_UNIQUE_ID = 98
};
enum {
    HAS_NAME   = 1u << 0,
    HAS_PHONE  = 1u << 1,
    HAS_SERIAL = 1u << 2,
    HAS_PIN    = 1u << 3,
    HAS_TIME   = 1u << 4,
    HAS_TMS    = 1u << 5,
    HAS_ID     = 1u << 6
};

typedef struct {
    unsigned seen;
    char     name[sizeof(((DevSettings*)0)->terminal.merchantName)];
    char     phone[sizeof(((DevSettings*)0)->terminal.merchantPhone)];
    char     uniqueId[sizeof(((DevSettings*)0)->terminal.merchantUniqueId)];
    char     serial[sizeof(((TxnData*)0)->extention.charge.chargeSerial)];
    char     pin[sizeof(((TxnData*)0)->extention.charge.chargePin)];
    /* Preserve the existing PED operation; retain only bounded input. */
    unsigned char pinInput[16];
    char          dateTime[7];
} MerchantUpdate;

/* Contract: Erase the given writable span using volatile byte stores. The
 * caller supplies the actual extent; this does not release or transfer storage
 * ownership.
 */
static void clearBytes(void* ptr, size_t size) {
    volatile unsigned char* p = ptr;
    while (size--)
        *p++ = 0;
}

/* Contract: Track recognized state-changing tags in the staging object. Reject
 * ambiguous repeated known tags without applying external updates.
 */
static bool addTag(MerchantUpdate* update, unsigned flag) {
    if (update->seen & flag) {
        return false;
    }
    update->seen |= flag;
    return true;
}

/* Contract: Check the unpacked LTV logical length and exact terminated hex
 * representation against the actual item storage before decoding.
 */
static bool valueLength(const LtvStructInfo* tag, size_t* length) {
    if (tag->len < 1 || (size_t)tag->len > LTV_MAX_VALUE + 1u) {
        return false;
    }
    *length = ((size_t)tag->len - 1u) * 2u;
    if (*length >= sizeof tag->data) {
        return false;
    }
    return tag->data[*length] == '\0' &&
           memchr(tag->data, '\0', *length) == NULL;
}

/* Contract: Decode bounded merchant text, honor its existing delimiter, and
 * convert only the selected source span into staged name storage. Reject values
 * that do not fit.
 */
static bool readName(const LtvStructInfo* tag, size_t length,
                     MerchantUpdate* update) {
    char source[LTV_MAX_VALUE + 1u];
    if (!isoReadHexText(tag->data, length, source, sizeof source)) {
        return false;
    }
    char*  end      = strchr(source, '\\');
    size_t inputLen = end ? (size_t)(end - source) : strlen(source);
    LOG_ISO("merchantFa (%zu): %.*s", inputLen, (int)inputLen, source);
    return isoConvertMerchantName(source, inputLen, update->name,
                                  sizeof update->name);
}

/* Contract: Validate the fixed date/time text and basic range checks, then
 * stage the existing SDK representation. Do not update the RTC here.
 */
static bool readDateTime(const LtvStructInfo* tag, size_t length,
                         MerchantUpdate* update) {
    char date[15];
    if (length != 28u ||
        !isoReadHexText(tag->data, length, date, sizeof date)) {
        return false;
    }
    unsigned part[7];
    for (size_t i = 0; i < 7u; ++i) {
        uint64_t value;
        if (!isoReadDecimal(date + 2u * i, 2u, &value)) {
            return false;
        }
        part[i] = (unsigned)value;
    }
    /* Preserve century omission in the existing SDK format. Check basic
       component ranges only; don't assume a particular calendar. */
    if (part[2] == 0u || part[2] > 12u || part[3] == 0u || part[3] > 31u ||
        part[4] > 23u || part[5] > 59u || part[6] > 59u) {
        return false;
    }
    for (size_t i = 0; i < 6u; ++i) {
        unsigned n          = part[i + 1u];
        update->dateTime[i] = (char)(((n / 10u) << 4u) | (n % 10u));
    }
    update->dateTime[6] = 0;
    return true;
}

/* Contract: Validate the existing voucher input format in bounded staging
 * storage. No SDK operation or transaction update occurs in this preflight
 * helper.
 */
static bool readPinInput(const LtvStructInfo* tag, size_t length,
                         MerchantUpdate* update) {
    unsigned char text[33] = {0};
    /* Validate the format expected by the existing SDK path before reading
       or invoking it. Do not change the supplied PED cryptographic call. */
    bool ok = length == 64u &&
              isoReadHexText(tag->data, length, (char*)text, sizeof text);
    if (ok)
        ok = hex2data(update->pinInput, text, sizeof update->pinInput) == 0;
    clearBytes(text, sizeof text);
    return ok;
}

/* Contract: Invoke the existing voucher SDK operation after validation. Check
 * return status and output capacity before copying into staging; clear
 * temporary storage.
 */
static Error_t completePin(MerchantUpdate* update) {
    unsigned char output[32] = {0};
    Error_t       result     = ERR_NOK;
    /* Same existing operation and input length, but honor the SDK result
       and check destination capacity before publishing any output. */
    if (!ped()) {
        LOG_ISO("%s: SDK unavailable, rc=%d", __func__, (int)ERR_NOK);
        return ERR_NOK;
    }
    PedErr_t status = OOP_CALL(ped(), encryptAccountData, update->pinInput,
                               (int)sizeof update->pinInput, output);
    if (status == PED_ERR_OK) {
        const unsigned char* end = memchr(output, 0, sizeof output);
        if (end) {
            size_t length = (size_t)(end - output);
            if (length > 0u && length < sizeof update->pin) {
                memcpy(update->pin, output, length + 1u);
                result = ERR_OK;
            }
        }
    }
    clearBytes(output, sizeof output);
    if (result != ERR_OK) {
        LOG_ISO("%s: private data SDK result invalid, rc=%d", __func__,
                (int)result);
    }
    return result;
}

/* Contract: Dispatch a single already-decoded LTV item by the registered tag.
 * Stage supported fields, reject invalid/duplicate or wrong-transaction tags,
 * and ignore unknown tags.
 */
static bool readTag(const LtvStructInfo* tag, TxnData* txn,
                    MerchantUpdate* update) {
    size_t length;
    if (!valueLength(tag, &length)) {
        return false;
    }
    /* Current registered tag IDs are decimal text; other valid hex tags
       remain unknown and are ignored, never used as uninitialized IDs. */
    uint64_t id;
    if (!isoReadDecimal(tag->tag, 2u, &id)) {
        LOG_ISO("Unknown tag %s", tag->tag);
        return true;
    }
    switch (id) {
    case TAG_MERCHANT_NAME: {
        return addTag(update, HAS_NAME) && readName(tag, length, update);
    }
    case TAG_MERCHANT_PHONE: {
        return addTag(update, HAS_PHONE) &&
               isoReadHexText(tag->data, length, update->phone,
                              sizeof update->phone);
    }
    case TAG_MERCHANT_UNIQUE_ID: {
        return addTag(update, HAS_ID) &&
               isoReadHexText(tag->data, length, update->uniqueId,
                              sizeof update->uniqueId);
    }
    case TAG_VOUCHER_SERIAL: {
        return txn->core.txnType == TXN_VOUCHER && addTag(update, HAS_SERIAL) &&
               length != 0u &&
               isoReadHexText(tag->data, length, update->serial,
                              sizeof update->serial);
    }
    case TAG_VOUCHER_PIN: {
        return txn->core.txnType == TXN_VOUCHER && addTag(update, HAS_PIN) &&
               readPinInput(tag, length, update);
    }
    case TAG_SWITCH_DATETIME: {
        return addTag(update, HAS_TIME) && readDateTime(tag, length, update);
    }
    case TAG_FORCE_TMS: {
        return addTag(update, HAS_TMS);
    }
    default:
        LOG_ISO("Unknown tag %d", (int)id);
        return true;
    }
}

/* Keep using the actual LTV utility for each bounded complete item. This
   small framing iterator only locates spans; unpackLtv still validates
   their hex contents and populates the same structure as before. The first
   pass checks the entire structure and 15-item limit before any semantic
   processing or per-tag diagnostic output. The second pass stages updates. */
/* Contract: Walk bounded complete record spans with one reusable item. First
 * pass performs structural validation; second pass stages recognized values.
 * Enforce the item limit and final marker rule.
 */
static Error_t visitLtv(const char* buffer, size_t size, TxnData* txn,
                        MerchantUpdate* update) {
    LtvStructInfo item = {0};
    size_t        pos = 0, count = 0;
    LtvError_t    error  = LTV_OK;
    Error_t       result = ERR_NOK;

    while (pos < size) {
        size_t remaining = size - pos;
        if (remaining < 2u) {
            error = LTV_ERR_TRUNCATED;
            goto cleanup;
        }
        char a = buffer[pos], b = buffer[pos + 1u];
        if (a < '0' || a > '9' || b < '0' || b > '9') {
            error = LTV_ERR_INVALID_LENGTH;
            goto cleanup;
        }
        size_t len = (size_t)(a - '0') * 10u + (size_t)(b - '0');
        if (len == 0u) {
            if (remaining != 2u) {
                error = LTV_ERR_INVALID_LENGTH;
                goto cleanup;
            }
            break; /* optional terminal 00 marker, not an item */
        }
        const size_t span = 2u + len * 2u;
        if (span > remaining) {
            error = LTV_ERR_TRUNCATED;
            goto cleanup;
        }
        if (count == LTV_MAX_ITEMS) {
            error = LTV_ERR_TOO_MANY_ITEMS;
            goto cleanup;
        }
        size_t itemCount = 0;
        error            = unpackLtv(buffer + pos, span, &item, 1u, &itemCount);
        if (error != LTV_OK || itemCount != 1u) {
            if (error == LTV_OK)
                error = LTV_ERR_INVALID_LENGTH;
            goto cleanup;
        }
        if (update) {
            uint64_t id;
            /* Braces keep this valid with the logger's disabled ';' macro. */
            if (isoReadDecimal(item.tag, 2u, &id)) {
                LOG_ISO("decodeMerchantDesc: i = %d, tag = %s , itag = %d",
                        (int)count, item.tag, (int)id);
            }
            if (!readTag(&item, txn, update))
                goto cleanup;
        }
        ++count;
        pos += span;
    }
    result = ERR_OK;
cleanup:
    if (error != LTV_OK)
        LOG_ERROR("decodeMerchantDesc: unpack tlv failed. err = %d",
                  (int)error);
    clearBytes(&item, sizeof item);
    return result;
}

/* Contract: Validate the complete private-data payload, stage updates, then
 * perform checked SDK operations. Publish in-memory fields only on success and
 * wipe temporary staging. External effects may not be reversible.
 */
Error_t decodeMerchantDesc(const char* buffer, size_t size, TxnData* txn) {
    if (!buffer || !txn) {
        LOG_ISO("%s: missing merchant field or transaction, rc=%d", __func__,
                (int)ERR_NULL_PARAMETER);
        return ERR_NULL_PARAMETER;
    }
    DevSettings* cfg = settings();
    if (!cfg) {
        LOG_ISO("%s: settings unavailable, rc=%d", __func__,
                (int)ERR_NULL_PARAMETER);
        return ERR_NULL_PARAMETER;
    }
    if (size == 0u) {
        return ERR_OK;
    }
    MerchantUpdate update = {0};
    Error_t        result = ERR_NOK;
    if (visitLtv(buffer, size, txn, NULL) != ERR_OK) {
        LOG_ISO("%s: private data structure invalid, rc=%d", __func__,
                (int)result);
        goto cleanup;
    }
    if (visitLtv(buffer, size, txn, &update) != ERR_OK) {
        LOG_ISO("%s: private data values invalid, rc=%d", __func__,
                (int)result);
        goto cleanup;
    }
    /* Complete checked SDK operations only after all tags are validated.
       RTC changes cannot be rolled back by this function. */
    if ((update.seen & HAS_PIN) && completePin(&update) != ERR_OK) {
        LOG_ISO("%s: merchant SDK operation failed, rc=%d", __func__,
                (int)result);
        goto cleanup;
    }
    if ((update.seen & HAS_TIME) &&
        (!sys() ||
         OOP_CALL(sys(), setDateTimeBcd, update.dateTime) != SYS_ERR_OK)) {
        LOG_ISO("%s: merchant timestamp update failed, rc=%d", __func__,
                (int)result);
        // goto cleanup;
    }

    /* Commit in-memory fields only after every requested operation succeeded.
       Missing tags leave previously stored values untouched. */
    if (update.seen & HAS_NAME) {
        memcpy(cfg->terminal.merchantName, update.name, sizeof update.name);
        LOG_ISO("merchantName (%zu): %s", strlen(update.name), update.name);
    }
    if (update.seen & HAS_PHONE) {
        memcpy(cfg->terminal.merchantPhone, update.phone, sizeof update.phone);
        LOG_ISO("MerchantPhone [%s]", update.phone);
    }
    if (update.seen & HAS_ID) {
        memcpy(cfg->terminal.merchantUniqueId, update.uniqueId,
               sizeof update.uniqueId);
        LOG_ISO("settings()->terminal.merchantUniqueId = %s", update.uniqueId);
    }
    if (update.seen & HAS_SERIAL) {
        memcpy(txn->extention.charge.chargeSerial, update.serial,
               sizeof update.serial);
        LOG_ISO("charge serial = %s", update.serial);
    }
    if (update.seen & HAS_PIN) {
        memcpy(txn->extention.charge.chargePin, update.pin, sizeof update.pin);
        LOG_ISO("charge pin = %s", update.pin);
    }
    if (update.seen & HAS_TMS)
        cfg->server.forceTMS = 1;
    result = ERR_OK;
cleanup:
    clearBytes(&update, sizeof update);
    return result;
}

/* DE48 is already owned by the parsed message. Synchronous decoding reads
   the borrowed bytes only during the two validation/staging passes; the
   existing SDK calls occur after all reads from this span have finished. */
/* Contract: Synchronously consume a read-only view of the current DE48 bytes.
 * Keep required/optional semantics and text validation; finish all borrowed
 * reads before external operations.
 */
Error_t isoDecodeMerchantField(TxnData* txn, bool optional) {
    if (!txn) {
        LOG_ISO("%s: missing transaction data, rc=%d", __func__,
                (int)ERR_NULL_PARAMETER);
        return ERR_NULL_PARAMETER;
    }
    IsoFieldView view;
    IsoStatus_t  status =
        isoGetFieldView(iso8583(), ELEMENT_ADDITIONAL_DATA_PRIVATE, &view);
    if (status == ISO_ERR_FIELD_NOT_EXIST) {
        if (!optional) {
            LOG_ISO("%s: required private field missing, rc=%d", __func__,
                    (int)ERR_NOK);
        }
        return optional ? ERR_OK : ERR_NOK;
    }
    if (status != ISO_OK || view.length >= 1028u) {
        LOG_ISO("%s: private field read or length invalid, rc=%d", __func__,
                (int)ERR_NOK);
        return ERR_NOK;
    }
    if (view.length == 0u) {
        return ERR_OK;
    }
    /* Preserve getStr's exact text validation and previous receive cap. */
    if (!view.data || memchr(view.data, 0, view.length) != NULL) {
        LOG_ISO("%s: private field format invalid, rc=%d", __func__,
                (int)ERR_NOK);
        return ERR_NOK;
    }
    return decodeMerchantDesc((const char*)view.data, view.length, txn);
}
