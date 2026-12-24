/* Application trace revision (diagnostics only): Bounded response-field conversions, balance interpretation and merchant-name
 * mapping. Helpers validate complete spans and publish only checked results.
 * Define ISO8583_TRACE_ENABLED=1 for metadata-only control-flow tracing.
 */
#include "isoResponseFields.h"
#include "isoTrace.h"
#include "logger.h"
#include <string.h>

/* Contract: Parse a nonempty exact decimal span with overflow checking. Leave the
 * destination unchanged on failure.
 */
bool isoReadDecimal(const char* text, size_t length, uint64_t* out) {
    ISO_TRACE_ENTER();
    if (!text || !out || !length)
        ISO_TRACE_RETURN_BOOL(bool, (false));
    uint64_t value = 0;
    for (size_t i = 0; i < length; ++i) {
        char c = text[i];
        if (c < '0' || c > '9')
            ISO_TRACE_RETURN_BOOL(bool, (false));
        uint64_t digit = (uint64_t)(c - '0');
        if (value > (UINT64_MAX - digit) / 10u)
            ISO_TRACE_RETURN_BOOL(bool, (false));
        value = value * 10u + digit;
    }
    *out = value;
    ISO_TRACE_RETURN_BOOL(bool, (true));
}

/* Contract: Classify one ASCII hexadecimal character for internal text decoding. Its
 * returned nibble may originate from data, so trace only entry and return
 * location, never the value.
 */
static int hexValue(char c) {
    ISO_TRACE_ENTER();
    if (c >= '0' && c <= '9') ISO_TRACE_RETURN(int, (c - '0'));
    if (c >= 'A' && c <= 'F') ISO_TRACE_RETURN(int, (c - 'A' + 10));
    if (c >= 'a' && c <= 'f') ISO_TRACE_RETURN(int, (c - 'a' + 10));
    ISO_TRACE_RETURN(int, (-1));
}

/* Contract: Validate an exact even-length hexadecimal text span and destination capacity
 * before copying decoded text. Reject embedded NUL and leave output unchanged
 * on failure.
 */
bool isoReadHexText(const char* hex, size_t length, char* out, size_t capacity) {
    ISO_TRACE_ENTER();
    if (!hex || !out || !capacity || length % 2u || length / 2u >= capacity)
        ISO_TRACE_RETURN_BOOL(bool, (false));
    for (size_t i = 0; i < length; i += 2u) {
        int hi = hexValue(hex[i]);
        int lo = hexValue(hex[i + 1u]);
        if (hi < 0 || lo < 0 || (hi == 0 && lo == 0))
            ISO_TRACE_RETURN_BOOL(bool, (false));
    }
    /* Write only after the complete span has been validated. */
    for (size_t i = 0; i < length; i += 2u)
        ((unsigned char*)out)[i / 2u] = (unsigned char)(hexValue(hex[i]) * 16 +
                                                      hexValue(hex[i + 1u]));
    out[length / 2u] = '\0';
    ISO_TRACE_RETURN_BOOL(bool, (true));
}

/* Contract: Check one complete additional-amount record in the current confirmed host
 * profile. Preserve unsigned magnitude for both credit/debit; do not derive
 * business policy from its sign.
 */
static bool readBalanceRecord(const char* record, uint64_t* amount) {
    ISO_TRACE_ENTER();
    uint64_t attributes;
    /* account type (2), amount type (2), currency (3), sign (1), amount (12). */
    if (!isoReadDecimal(record, 7u, &attributes))
        ISO_TRACE_RETURN_BOOL(bool, (false));
    if (record[7] != 'C' && record[7] != 'D')
        ISO_TRACE_RETURN_BOOL(bool, (false));
    if (!isoReadDecimal(record + 8u, 12u, amount))
        ISO_TRACE_RETURN_BOOL(bool, (false));
    /* Host-confirmed policy: display unsigned magnitude for both C and D. */
    ISO_TRACE_RETURN_BOOL(bool, (true));
}

/* Contract: Read the first two valid DE54 records, or DE4 only when DE54 is absent.
 * Stage results and publish the exact outcome on success; malformed present
 * DE54 never triggers fallback.
 */
Error_t isoReadBalanceAmounts(Iso8583* iso, IsoBalanceAmounts* out) {
    ISO_TRACE_ENTER();
    if (!iso || !out)
        ISO_TRACE_RETURN_STATUS(Error_t, (ERR_NULL_PARAMETER));
    IsoBalanceAmounts next = {0};
    /* Current OSCAR profile: DE54 LLLVAR up to 120 characters, DE4 N12. */
    char extra[121];
    IsoStatus_t status = iso->getStr(ELEMENT_ADDITIONAL_AMOUNTS, extra, sizeof extra);
    if (status == ISO_OK) {
        size_t length = strlen(extra);
        if (length < 40u || length % 20u != 0u)
            ISO_TRACE_RETURN_STATUS(Error_t, (ERR_NOK));
        if (!readBalanceRecord(extra, &next.available) ||
            !readBalanceRecord(extra + 20u, &next.ledger))
            ISO_TRACE_RETURN_STATUS(Error_t, (ERR_NOK));
        next.fromAdditionalAmounts = true;
        LOG_ISO("decodeBalanceValue::str[%s]", extra);
        LOG_ISO("decodeBalanceValue::str[%s]", extra + 20u);
    } else if (status == ISO_ERR_FIELD_NOT_EXIST) {
        char amount[13];
        if (iso->getStr(ELEMENT_AMOUNT_TRANSACTION, amount, sizeof amount) != ISO_OK ||
            strlen(amount) != 12u ||
            !isoReadDecimal(amount, 12u, &next.available))
            ISO_TRACE_RETURN_STATUS(Error_t, (ERR_NOK));
        /* Legacy DE4 fallback supplies available balance only. */
        next.ledger = 0;
    } else {
        ISO_TRACE_RETURN_STATUS(Error_t, (ERR_NOK));
    }
    *out = next;
    ISO_TRACE_RETURN_STATUS(Error_t, (ERR_OK));
}

/* Exact column 4 and corresponding strings from the supplied converter.
   Store only this read-only mapping, not the unused columns or a stack copy.
   Match the original first-match/drop-unmapped-character behavior. */
static const struct { unsigned char code; char text[5]; } merchantNameMap[] = {
    {0x20, " "}, {0x2D, " "},
    {0x30, "0"}, {0x31, "1"}, {0x32, "2"}, {0x33, "3"}, {0x34, "4"},
    {0x35, "5"}, {0x36, "6"}, {0x37, "7"}, {0x38, "8"}, {0x39, "9"},
    {0xA1, "،"}, {0xDC, "~"}, {0x3F, "؟"}, {0xC2, "آ"},
    {0xC6, "ئ"}, {0xC1, "ء"}, {0xC7, "ا"}, {0xC8, "ب"},
    {0x81, "پ"}, {0xCA, "ت"}, {0xCB, "ث"}, {0xCC, "ج"},
    {0x8D, "چ"}, {0xCD, "ح"}, {0xCE, "خ"}, {0xCF, "د"},
    {0xD0, "ذ"}, {0xD1, "ر"}, {0xD2, "ز"}, {0x8E, "ژ"},
    {0xD3, "س"}, {0xD4, "ش"}, {0xD5, "ص"}, {0xD6, "ض"},
    {0xD8, "ط"}, {0xD9, "ظ"}, {0xDA, "ع"}, {0xDB, "غ"},
    {0xDD, "ف"}, {0xDE, "ق"}, {0xDF, "ک"}, {0x98, "ک"},
    {0x90, "گ"}, {0xE1, "ل"}, {0xE3, "م"}, {0xE4, "ن"},
    {0xE6, "و"}, {0xE5, "ه"}, {0xEC, "ی"}, {0xED, "ی"}
};

/* Contract: Specialize the supplied converter column for merchant text with bounded
 * output. Preserve first-match/drop-unmapped behavior and reject overlong
 * output without publishing a partial merchant name.
 */
bool isoConvertMerchantName(const char* source, size_t length,
                            char* out, size_t capacity) {
    ISO_TRACE_ENTER();
    if (!out || !capacity)
        ISO_TRACE_RETURN_BOOL(bool, (false));
    out[0] = '\0';
    if (!source)
        ISO_TRACE_RETURN_BOOL(bool, (false));
    size_t used = 0;
    for (size_t i = 0; i < length; ++i) {
        unsigned char c = (unsigned char)source[i];
        for (size_t j = 0; j < sizeof merchantNameMap / sizeof merchantNameMap[0]; ++j) {
            if (merchantNameMap[j].code != c)
                continue;
            const char* text = merchantNameMap[j].text;
            size_t n = strlen(text);
            if (n >= capacity - used) {
                out[0] = '\0';
                ISO_TRACE_RETURN_BOOL(bool, (false));
            }
            memcpy(out + used, text, n);
            used += n;
            break;
        }
    }
    out[used] = '\0';
    ISO_TRACE_RETURN_BOOL(bool, (true));
}
