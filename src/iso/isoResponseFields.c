#include "isoResponseFields.h"
#include "logger.h"
#include <string.h>

bool isoReadDecimal(const char* text, size_t length, uint64_t* out) {
    if (!text || !out || !length)
        return false;
    uint64_t value = 0;
    for (size_t i = 0; i < length; ++i) {
        char c = text[i];
        if (c < '0' || c > '9')
            return false;
        uint64_t digit = (uint64_t)(c - '0');
        if (value > (UINT64_MAX - digit) / 10u)
            return false;
        value = value * 10u + digit;
    }
    *out = value;
    return true;
}

static int hexValue(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

bool isoReadHexText(const char* hex, size_t length, char* out, size_t capacity) {
    if (!hex || !out || !capacity || length % 2u || length / 2u >= capacity)
        return false;
    for (size_t i = 0; i < length; i += 2u) {
        int hi = hexValue(hex[i]);
        int lo = hexValue(hex[i + 1u]);
        if (hi < 0 || lo < 0 || (hi == 0 && lo == 0))
            return false;
    }
    /* Write only after the complete span has been validated. */
    for (size_t i = 0; i < length; i += 2u)
        ((unsigned char*)out)[i / 2u] = (unsigned char)(hexValue(hex[i]) * 16 +
                                                      hexValue(hex[i + 1u]));
    out[length / 2u] = '\0';
    return true;
}

static bool readBalanceRecord(const char* record, uint64_t* amount) {
    uint64_t attributes;
    /* account type (2), amount type (2), currency (3), sign (1), amount (12). */
    if (!isoReadDecimal(record, 7u, &attributes))
        return false;
    if (record[7] != 'C' && record[7] != 'D')
        return false;
    if (!isoReadDecimal(record + 8u, 12u, amount))
        return false;
    /* Host-confirmed policy: display unsigned magnitude for both C and D. */
    return true;
}

Error_t isoReadBalanceAmounts(Iso8583* iso, IsoBalanceAmounts* out) {
    if (!iso || !out)
        return ERR_NULL_PARAMETER;
    IsoBalanceAmounts next = {0};
    /* Current OSCAR profile: DE54 LLLVAR up to 120 characters, DE4 N12. */
    char extra[121];
    IsoStatus_t status = iso->getStr(ELEMENT_ADDITIONAL_AMOUNTS, extra, sizeof extra);
    if (status == ISO_OK) {
        size_t length = strlen(extra);
        if (length < 40u || length % 20u != 0u)
            return ERR_NOK;
        if (!readBalanceRecord(extra, &next.available) ||
            !readBalanceRecord(extra + 20u, &next.ledger))
            return ERR_NOK;
        next.fromAdditionalAmounts = true;
        LOG_ISO("decodeBalanceValue::str[%s]", extra);
        LOG_ISO("decodeBalanceValue::str[%s]", extra + 20u);
    } else if (status == ISO_ERR_FIELD_NOT_EXIST) {
        char amount[13];
        if (iso->getStr(ELEMENT_AMOUNT_TRANSACTION, amount, sizeof amount) != ISO_OK ||
            strlen(amount) != 12u ||
            !isoReadDecimal(amount, 12u, &next.available))
            return ERR_NOK;
        /* Legacy DE4 fallback supplies available balance only. */
        next.ledger = 0;
    } else {
        return ERR_NOK;
    }
    *out = next;
    return ERR_OK;
}
