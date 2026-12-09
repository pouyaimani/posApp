#include "ltv.h"
#include "logger.h"
#include <string.h>
#include <limits.h>

#define LTV_MAX_VALUE_BYTES 98u

typedef struct {
    char*  data;
    size_t capacity;
    size_t used;
} LtvWriter;

static bool decimal(char ch) { return ch >= '0' && ch <= '9'; }

static bool hexDigit(char ch) {
    return decimal(ch) || (ch >= 'A' && ch <= 'F') || (ch >= 'a' && ch <= 'f');
}

static char toHex(unsigned value) {
    return (char)(value < 10u ? '0' + value : 'A' + value - 10u);
}

static bool writerInit(LtvWriter* writer, char* buff, size_t capacity) {
    if (!buff || capacity == 0u) {
        LOG_ISO("ISO[LTV] invalid output buffer");
        return false;
    }

    buff[0]          = '\0';
    writer->data     = buff;
    writer->capacity = capacity;
    writer->used     = 0u;
    return true;
}

static bool appendTag(LtvWriter* writer, unsigned tag, const char* value) {
    size_t   len = 0u;
    size_t   needed;
    size_t   wireLen;
    size_t   i;
    unsigned byte;
    char*    dst;

    if (!value || tag > 99u)
        return false;

    /* Stop scanning once the two-digit wire length would overflow. */
    while (len <= LTV_MAX_VALUE_BYTES && value[len] != '\0')
        ++len;

    if (len > LTV_MAX_VALUE_BYTES) {
        LOG_ISO("ISO[LTV] tag=%u value too long", tag);
        return false;
    }

    needed = 4u + 2u * len;

    /* Leave room for the terminating NUL. */
    if (needed >= writer->capacity - writer->used) {
        LOG_ISO("ISO[LTV] tag=%u insufficient output capacity", tag);
        return false;
    }

    dst     = writer->data + writer->used;
    wireLen = len + 1u;

    dst[0] = (char)('0' + wireLen / 10u);
    dst[1] = (char)('0' + wireLen % 10u);
    dst[2] = (char)('0' + tag / 10u);
    dst[3] = (char)('0' + tag % 10u);

    for (i = 0u; i < len; ++i) {
        byte             = (unsigned)(unsigned char)value[i];
        dst[4u + i * 2u] = toHex(byte >> 4u);
        dst[5u + i * 2u] = toHex(byte & 0x0Fu);
    }

    writer->used += needed;
    writer->data[writer->used] = '\0';
    return true;
}

static bool appendBase(LtvWriter* writer, const char* serial,
                       const char* version, int lang) {
    return appendTag(writer, 1u, serial) && appendTag(writer, 2u, version) &&
           appendTag(writer, 3u, lang == 1 ? "1" : "0");
}

static bool writerFinish(LtvWriter* writer, bool ok) {
    if (!ok) {
        writer->data[0] = '\0';
        LOG_ISO("ISO[LTV] encoding failed");
        return false;
    }

    LOG_ISO("ISO[LTV] encoded len=%lu", (unsigned long)writer->used);
    return true;
}

bool setCommonLtv(const char* deviceSerial, const char* version, int iLang,
                  char* buff, size_t capacity) {
    LtvWriter writer;
    bool      ok;

    if (!writerInit(&writer, buff, capacity))
        return false;

    ok = appendBase(&writer, deviceSerial, version, iLang) &&
         appendTag(&writer, 4u, "T32G");
    return writerFinish(&writer, ok);
}

bool setVoucherLtv(const char* deviceSerial, const char* version, int iLang,
                   const char* code, char* buff, size_t capacity) {
    LtvWriter writer;
    bool      ok;

    if (!writerInit(&writer, buff, capacity))
        return false;

    ok = appendBase(&writer, deviceSerial, version, iLang) &&
         appendTag(&writer, 14u, code);
    return writerFinish(&writer, ok);
}

bool setTopupLtv(const char* deviceSerial, const char* version, int iLang,
                 const char* code, const char* phone, char* buff,
                 size_t capacity) {
    LtvWriter writer;
    bool      ok;

    if (!writerInit(&writer, buff, capacity))
        return false;

    ok = appendBase(&writer, deviceSerial, version, iLang) &&
         appendTag(&writer, 14u, code) && appendTag(&writer, 8u, phone);
    return writerFinish(&writer, ok);
}

bool setBillLtv(const char* deviceSerial, const char* version, int iLang,
                const char* billId, const char* paymentId, char* buff,
                size_t capacity) {
    LtvWriter writer;
    bool      ok;

    if (!writerInit(&writer, buff, capacity))
        return false;

    ok = appendBase(&writer, deviceSerial, version, iLang) &&
         appendTag(&writer, 6u, billId) && appendTag(&writer, 7u, paymentId);
    return writerFinish(&writer, ok);
}

int unpackLtv(const char* buffer, size_t len, LtvStructInfo* tags,
              size_t capacity) {
    size_t pos   = 0u;
    size_t count = 0u;
    size_t wireLen;
    size_t valueLen;
    size_t i;

    if (!buffer || (!tags && capacity != 0u)) {
        LOG_ISO("ISO[LTV] invalid decoding arguments");
        return -1;
    }

    while (pos < len) {
        if (len - pos < 2u || !decimal(buffer[pos]) ||
            !decimal(buffer[pos + 1u]))
            goto invalid;

        wireLen = (size_t)(buffer[pos] - '0') * 10u +
                  (size_t)(buffer[pos + 1u] - '0');
        pos += 2u;

        if (wireLen == 0u) {
            /* Preserve optional legacy end marker, reject hidden data. */
            while (pos < len) {
                if (len - pos < 2u || buffer[pos] != '0' ||
                    buffer[pos + 1u] != '0')
                    goto invalid;
                pos += 2u;
            }
            break;
        }

        if (wireLen * 2u > len - pos || !decimal(buffer[pos]) ||
            !decimal(buffer[pos + 1u]))
            goto invalid;

        valueLen = (wireLen - 1u) * 2u;

        if (valueLen >= sizeof(((LtvStructInfo*)0)->data))
            goto invalid;

        for (i = 0u; i < valueLen; ++i) {
            if (!hexDigit(buffer[pos + 2u + i]))
                goto invalid;
        }

        if (count >= (size_t)INT_MAX)
            goto invalid;

        if (tags) {
            if (count >= capacity) {
                LOG_ISO("ISO[LTV] tag capacity exceeded");
                return -1;
            }

            memset(&tags[count], 0, sizeof(tags[count]));
            tags[count].len = (int)wireLen;
            memcpy(tags[count].tag, buffer + pos, 2u);
            memcpy(tags[count].data, buffer + pos + 2u, valueLen);
        }

        ++count;
        pos += wireLen * 2u;
    }

    LOG_ISO("ISO[LTV] decoded tags=%lu", (unsigned long)count);
    return (int)count;

invalid:
    LOG_ISO("ISO[LTV] malformed data offset=%lu", (unsigned long)pos);
    return -1;
}
