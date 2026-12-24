/* Transaction-private DE48 decoding, separate from the request setters. */
#include "isoHelper.h"
#include "isoResponseFields.h"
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
    TAG_MERCHANT_NAME = 31, TAG_MERCHANT_PHONE = 34,
    TAG_VOUCHER_SERIAL = 40, TAG_VOUCHER_PIN = 41,
    TAG_SWITCH_DATETIME = 50, TAG_FORCE_TMS = 94,
    TAG_MERCHANT_UNIQUE_ID = 98
};
enum {
    HAS_NAME = 1u << 0, HAS_PHONE = 1u << 1, HAS_SERIAL = 1u << 2,
    HAS_PIN = 1u << 3, HAS_TIME = 1u << 4, HAS_TMS = 1u << 5, HAS_ID = 1u << 6
};

typedef struct {
    unsigned seen;
    char name[sizeof(((DevSettings*)0)->terminal.merchantName)];
    char phone[sizeof(((DevSettings*)0)->terminal.merchantPhone)];
    char uniqueId[sizeof(((DevSettings*)0)->terminal.merchantUniqueId)];
    char serial[sizeof(((TxnData*)0)->extention.charge.chargeSerial)];
    char pin[sizeof(((TxnData*)0)->extention.charge.chargePin)];
    /* Preserve the existing PED operation; retain only bounded input. */
    unsigned char pinInput[16];
    char dateTime[7];
} MerchantUpdate;

static void clearBytes(void* ptr, size_t size) {
    volatile unsigned char* p = ptr;
    while (size--)
        *p++ = 0;
}

static bool addTag(MerchantUpdate* update, unsigned flag) {
    if (update->seen & flag)
        return false;
    update->seen |= flag;
    return true;
}

static bool valueLength(const LtvStructInfo* tag, size_t* length) {
    if (tag->len < 1 || (size_t)tag->len > LTV_MAX_VALUE + 1u)
        return false;
    *length = ((size_t)tag->len - 1u) * 2u;
    if (*length >= sizeof tag->data)
        return false;
    return tag->data[*length] == '\0' &&
           memchr(tag->data, '\0', *length) == NULL;
}

static bool readName(const LtvStructInfo* tag, size_t length, MerchantUpdate* update) {
    char source[LTV_MAX_VALUE + 1u];
    if (!isoReadHexText(tag->data, length, source, sizeof source))
        return false;
    char* end = strchr(source, '\\');
    size_t inputLen = end ? (size_t)(end - source) : strlen(source);
    /* Supplied converter: input[256], and each input byte appends at
       most one NUL-terminated entry of winChar[52][5]. Four bytes per
       input byte is therefore a conservative verified output bound. */
    char converted[LTV_MAX_VALUE * 4u + 1u] = {0};
    LOG_ISO("merchantFa (%zu): %.*s", inputLen, (int)inputLen, source);
    convertStrNoNumber(source, (int)inputLen, 0, 4, 5, converted);
    const char* terminator = memchr(converted, 0, sizeof converted);
    if (!terminator)
        return false;
    size_t outputLen = (size_t)(terminator - converted);
    if (outputLen >= sizeof update->name)
        return false;
    memcpy(update->name, converted, outputLen + 1u);
    return true;
}

static bool readDateTime(const LtvStructInfo* tag, size_t length, MerchantUpdate* update) {
    char date[15];
    if (length != 28u || !isoReadHexText(tag->data, length, date, sizeof date))
        return false;
    unsigned part[7];
    for (size_t i = 0; i < 7u; ++i) {
        uint64_t value;
        if (!isoReadDecimal(date + 2u * i, 2u, &value))
            return false;
        part[i] = (unsigned)value;
    }
    /* Preserve century omission in the existing SDK format. Check basic
       component ranges only; don't assume a particular calendar. */
    if (part[2] == 0u || part[2] > 12u || part[3] == 0u || part[3] > 31u ||
        part[4] > 23u || part[5] > 59u || part[6] > 59u)
        return false;
    for (size_t i = 0; i < 6u; ++i) {
        unsigned n = part[i + 1u];
        update->dateTime[i] = (char)(((n / 10u) << 4u) | (n % 10u));
    }
    update->dateTime[6] = 0;
    return true;
}

static bool readPinInput(const LtvStructInfo* tag, size_t length, MerchantUpdate* update) {
    unsigned char text[33] = {0};
    /* Validate the format expected by the existing SDK path before reading
       or invoking it. Do not change the supplied PED cryptographic call. */
    bool ok = length == 64u && isoReadHexText(tag->data, length, (char*)text, sizeof text);
    if (ok)
        ok = hex2data(update->pinInput, text, sizeof update->pinInput) == 0;
    clearBytes(text, sizeof text);
    return ok;
}

static Error_t completePin(MerchantUpdate* update) {
    unsigned char output[32] = {0};
    Error_t result = ERR_NOK;
    /* Same existing operation and input length, but honor the SDK result
       and check destination capacity before publishing any output. */
    if (!ped())
        return ERR_NOK;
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
    return result;
}

static bool readTag(const LtvStructInfo* tag, TxnData* txn, MerchantUpdate* update) {
    size_t length;
    if (!valueLength(tag, &length))
        return false;
    /* Current registered tag IDs are decimal text; other valid hex tags
       remain unknown and are ignored, never used as uninitialized IDs. */
    uint64_t id;
    if (!isoReadDecimal(tag->tag, 2u, &id)) {
        LOG_ISO("Unknown tag %s", tag->tag);
        return true;
    }
    switch (id) {
    case TAG_MERCHANT_NAME:
        return addTag(update, HAS_NAME) && readName(tag, length, update);
    case TAG_MERCHANT_PHONE:
        return addTag(update, HAS_PHONE) &&
               isoReadHexText(tag->data, length, update->phone, sizeof update->phone);
    case TAG_MERCHANT_UNIQUE_ID:
        return addTag(update, HAS_ID) &&
               isoReadHexText(tag->data, length, update->uniqueId, sizeof update->uniqueId);
    case TAG_VOUCHER_SERIAL:
        return txn->core.txnType == TXN_VOUCHER && addTag(update, HAS_SERIAL) &&
               length != 0u && isoReadHexText(tag->data, length, update->serial, sizeof update->serial);
    case TAG_VOUCHER_PIN:
        return txn->core.txnType == TXN_VOUCHER && addTag(update, HAS_PIN) &&
               readPinInput(tag, length, update);
    case TAG_SWITCH_DATETIME:
        return addTag(update, HAS_TIME) && readDateTime(tag, length, update);
    case TAG_FORCE_TMS:
        return addTag(update, HAS_TMS);
    default:
        LOG_ISO("Unknown tag %d", (int)id);
        return true;
    }
}

Error_t decodeMerchantDesc(const char* buffer, size_t size, TxnData* txn) {
    if (!buffer || !txn)
        return ERR_NULL_PARAMETER;
    DevSettings* cfg = settings();
    if (!cfg)
        return ERR_NULL_PARAMETER;
    if (size == 0u)
        return ERR_OK;
    const size_t tagsSize = LTV_MAX_ITEMS * sizeof(LtvStructInfo);
    LtvStructInfo* tags = MEM_ALLOC(tagsSize);
    if (!tags) {
        LOG_ERROR(" allocating memory failed");
        return ERR_MEMORY_ALLOCATION;
    }
    memset(tags, 0, tagsSize);
    MerchantUpdate update = {0};
    Error_t result = ERR_NOK;
    size_t count = 0;
    LtvError_t error = unpackLtv(buffer, size, tags, LTV_MAX_ITEMS, &count);
    if (error != LTV_OK || count > LTV_MAX_ITEMS) {
        LOG_ERROR("decodeMerchantDesc: unpack tlv failed. err = %d", (int)error);
        goto cleanup;
    }
    for (size_t i = 0; i < count; ++i) {
        uint64_t id;
        if (isoReadDecimal(tags[i].tag, 2u, &id))
            LOG_ISO("decodeMerchantDesc: i = %d, tag = %s , itag = %d", (int)i,
                    tags[i].tag, (int)id);
        if (!readTag(&tags[i], txn, &update))
            goto cleanup;
    }
    /* Complete checked SDK operations only after all tags are validated.
       RTC changes cannot be rolled back by this function. */
    if ((update.seen & HAS_PIN) && completePin(&update) != ERR_OK)
        goto cleanup;
    if ((update.seen & HAS_TIME) &&
        (!sys() || OOP_CALL(sys(), setDateTimeBcd, update.dateTime) != SYS_ERR_OK))
        goto cleanup;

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
        memcpy(cfg->terminal.merchantUniqueId, update.uniqueId, sizeof update.uniqueId);
        LOG_ISO("settings()->terminal.merchantUniqueId = %s", update.uniqueId);
    }
    if (update.seen & HAS_SERIAL) {
        memcpy(txn->extention.charge.chargeSerial, update.serial, sizeof update.serial);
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
    clearBytes(tags, tagsSize);
    MEM_FREE(tags);
    return result;
}
