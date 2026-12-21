#include "ltv.h"
#include <string.h>

typedef struct {
    const char* tag;
    const char* value;
} Field;

static const char hex[] = "0123456789ABCDEF";

/* Three common fields followed by one or two transaction fields.
 * Two decimal digits cover one tag byte plus up to 98 value bytes. */
static LtvError_t pack(const char* serial, const char* version, int lang,
                       Field first, Field second, char* out, size_t outSize,
                       size_t* encodedLen) {
    const Field  fields[] = {{"01", serial},
                             {"02", version},
                             {"03", lang == 1 ? "1" : "0"},
                             first,
                             second};
    const size_t count    = second.tag ? 5U : 4U;
    size_t       lengths[5];
    size_t       required = 1; /* NUL */

    if (!encodedLen)
        return LTV_ERR_INVALID_PARAM;
    *encodedLen = 0;
    if (!out)
        return LTV_ERR_INVALID_PARAM;

    for (size_t i = 0; i < count; ++i) {
        const char* value = fields[i].value;
        if (!value)
            return LTV_ERR_INVALID_PARAM;
        size_t n = 0;
        while (n < 99 && value[n])
            ++n;
        if (n == 99)
            return LTV_ERR_INVALID_LENGTH;
        lengths[i] = n;
        required += 4 + 2 * n;
    }
    if (required > outSize)
        return LTV_ERR_BUFFER_TOO_SMALL;

    size_t pos = 0;
    for (size_t i = 0; i < count; ++i) {
        size_t len = lengths[i] + 1;
        out[pos++] = (char)('0' + len / 10);
        out[pos++] = (char)('0' + len % 10);
        out[pos++] = fields[i].tag[0];
        out[pos++] = fields[i].tag[1];
        for (size_t j = 0; j < lengths[i]; ++j) {
            unsigned char byte = (unsigned char)fields[i].value[j];
            out[pos++]         = hex[byte >> 4];
            out[pos++]         = hex[byte & 15];
        }
    }
    out[pos]    = '\0';
    *encodedLen = pos;
    return LTV_OK;
}

LtvError_t setCommonLtv(const char* serial, const char* version, int lang,
                        char* out, size_t outSize, size_t* encodedLen) {
    return pack(serial, version, lang, (Field){"04", "T32G"}, (Field){0}, out,
                outSize, encodedLen);
}

LtvError_t setVoucherLtv(const char* serial, const char* version, int lang,
                         const char* code, char* out, size_t outSize,
                         size_t* encodedLen) {
    return pack(serial, version, lang, (Field){"14", code}, (Field){0}, out,
                outSize, encodedLen);
}

LtvError_t setTopupLtv(const char* serial, const char* version, int lang,
                       const char* code, const char* phone, char* out,
                       size_t outSize, size_t* encodedLen) {
    return pack(serial, version, lang, (Field){"14", code},
                (Field){"08", phone}, out, outSize, encodedLen);
}

LtvError_t setBillLtv(const char* serial, const char* version, int lang,
                      const char* billId, const char* paymentId, char* out,
                      size_t outSize, size_t* encodedLen) {
    return pack(serial, version, lang, (Field){"06", billId},
                (Field){"07", paymentId}, out, outSize, encodedLen);
}

static int isHex(char c) {
    return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'F') ||
           (c >= 'a' && c <= 'f');
}

LtvError_t unpackLtv(const char* buffer, size_t bufferLen, LtvStructInfo* items,
                     size_t itemCapacity, size_t* itemCount) {
    if (!itemCount)
        return LTV_ERR_INVALID_PARAM;
    *itemCount = 0;
    if (!buffer || (!items && itemCapacity))
        return LTV_ERR_INVALID_PARAM;

    size_t pos = 0, count = 0;
    while (pos < bufferLen) {
        if (bufferLen - pos < 2)
            return LTV_ERR_TRUNCATED;
        char a = buffer[pos++], b = buffer[pos++];
        if (a < '0' || a > '9' || b < '0' || b > '9')
            return LTV_ERR_INVALID_LENGTH;
        int len = (a - '0') * 10 + (b - '0');
        if (len == 0) {
            if (pos != bufferLen)
                return LTV_ERR_INVALID_LENGTH;
            break;
        }
        size_t chars = (size_t)len * 2;
        if (chars > bufferLen - pos)
            return LTV_ERR_TRUNCATED;
        if (count == itemCapacity)
            return LTV_ERR_TOO_MANY_ITEMS;
        for (size_t j = 0; j < chars; ++j)
            if (!isHex(buffer[pos + j]))
                return LTV_ERR_INVALID_HEX;

        /* len <= 99, so at most 196 data characters plus NUL. */
        LtvStructInfo* item = &items[count++];
        item->len           = len;
        memcpy(item->tag, buffer + pos, 2);
        item->tag[2] = '\0';
        memcpy(item->data, buffer + pos + 2, chars - 2);
        item->data[chars - 2] = '\0';
        pos += chars;
    }
    *itemCount = count;
    return LTV_OK;
}
