/******************************************************************************/
/*                                                                            */
/* Copyright (C) 2005-2007 Oscar Sanderson                                    */
/*                                                                            */
/* This software is provided 'as-is', without any express or implied          */
/* warranty.  In no event will the author(s) be held liable for any damages   */
/* arising from the use of this software.                                     */
/*                                                                            */
/* Permission is granted to anyone to use this software for any purpose,      */
/* including commercial applications, and to alter it and redistribute it     */
/* freely, subject to the following restrictions:                             */
/*                                                                            */
/* 1. The origin of this software must not be misrepresented; you must not    */
/*    claim that you wrote the original software. If you use this software    */
/*    in a product, an acknowledgment in the product documentation would be   */
/*    appreciated but is not required.                                        */
/*                                                                            */
/* 2. Altered source versions must be plainly marked as such, and must not be */
/*    misrepresented as being the original software.                          */
/*                                                                            */
/* 3. This notice may not be removed or altered from any source distribution. */
/*                                                                            */
/******************************************************************************/
/*                                                                            */
/* ISO8583 field packers / unpackers                                          */
/*                                                                            */
/******************************************************************************/

#include "dl_iso8583_fields.h"
#include "logger.h"

/* Modified version: Steps 2, 3 and 6 - bounded codec, validated lengths and reduced duplication. */

/* Length prefixes are unsigned decimal packed BCD, not binary/hex.
   The parameter maxCount describes the wire prefix, not the payload length. */
static DL_ERR LengthFormat(DL_UINT8 varLen, size_t* prefixSize,
                           DL_UINT32* maxCount) {
    switch (varLen) {
    case kDL_ISO8583_FIXED:
        *prefixSize = 0;
        *maxCount = 0;
        break;
    case kDL_ISO8583_LLVAR:
        *prefixSize = 1;
        *maxCount = 99u;
        break;
    case kDL_ISO8583_LLLVAR:
        *prefixSize = 2;
        *maxCount = 999u;
        break;
    case kDL_ISO8583_LLLLVAR:
        *prefixSize = 2;
        *maxCount = 9999u;
        break;
    default:
        return kDL_ERR_OTHER;
    }
    return kDL_ERR_NONE;
}

static DL_UINT8 EncodeBcdByte(DL_UINT32 value) {
    /* The caller passes a value from 0 to 99. */
    return (DL_UINT8)(((value / 10u) << 4) | (value % 10u));
}

static DL_ERR DecodeLength(const DL_UINT8* prefix, size_t prefixSize,
                           DL_UINT32 maxCount, DL_UINT32* count) {
    size_t i;
    DL_UINT32 value = 0;

    for (i = 0; i < prefixSize; ++i) {
        DL_UINT8 hi = (DL_UINT8)(prefix[i] >> 4);
        DL_UINT8 lo = (DL_UINT8)(prefix[i] & 0x0fu);

        if (hi > 9u || lo > 9u)
            return kDL_ERR_OTHER;

        value = value * 100u + (DL_UINT32)hi * 10u + lo;
    }

    /* Also enforces the leading zero of a three-digit BCD prefix. */
    if (value > maxCount)
        return kDL_ERR_OTHER;

    *count = value;
    return kDL_ERR_NONE;
}

/* Source lengths are stored in field units; prefix counts follow the
   existing customized host convention. Do not silently truncate counts. */
static DL_ERR PackLength(DL_UINT16 field, const DL_ISO8583_FIELD_DEF* def,
                         DL_UINT32 actLen, int customLen, int packedDigits,
                         DL_UINT32* reqLen, DL_UINT8** cursor,
                         size_t* remaining) {
    size_t prefixSize;
    DL_UINT32 maxCount, wireCount, required, payloadSize, maxCheck;
    DL_ERR err;

    if (actLen > DL_MAX_UINT16)
        return kDL_ERR_OTHER;

    err = LengthFormat(def->varLen, &prefixSize, &maxCount);
    if (err)
        return err;

    if (prefixSize == 0) {
        required = def->len;
        wireCount = 0;
        if (actLen > required)
            return kDL_ERR_OTHER;
    } else {
        required = actLen;
        wireCount = actLen;
        maxCheck = actLen;

        if (customLen && def->varLen == kDL_ISO8583_LLVAR) {
            if (field == 35 && packedDigits) {
                /* Preserve the legacy outbound convention: one supplied pad
                   nibble is not counted by the length prefix. The logical
                   length, excluding that nibble, is the configured maximum. */
                if (actLen == 0 || actLen % 2u != 0)
                    return kDL_ERR_OTHER;
                wireCount = actLen - 1u;
                maxCheck = wireCount;
            } else if (field != 2 && field != 32 && field != 35) {
                /* Existing outbound half-count rule. Odd counts cannot be
                   represented exactly. Inbound policy is unchanged until
                   the host's direction-specific convention is confirmed. */
                if (actLen % 2u != 0)
                    return kDL_ERR_OTHER;
                wireCount = actLen / 2u;
            } else if (field == 35) {
                /* The supplied handler uses packed digits for this custom
                   convention. Do not guess its meaning for ASCII handlers. */
                return kDL_ERR_OTHER;
            }
        } else if (customLen && def->varLen == kDL_ISO8583_LLLVAR &&
                   field == 48) {
            if (actLen % 2u != 0)
                return kDL_ERR_OTHER;
            wireCount = actLen / 2u;
        }

        if (maxCheck > def->len || wireCount > maxCount)
            return kDL_ERR_OTHER;
    }

    payloadSize = packedDigits ? (required / 2u + required % 2u) : required;
    if (prefixSize > *remaining || payloadSize > *remaining - prefixSize)
        return kDL_ERR_OTHER;

    if (prefixSize == 1) {
        (*cursor)[0] = EncodeBcdByte(wireCount);
    } else if (prefixSize == 2) {
        (*cursor)[0] = EncodeBcdByte(wireCount / 100u);
        (*cursor)[1] = EncodeBcdByte(wireCount % 100u);
    }

    *cursor += prefixSize;
    *remaining -= prefixSize + (size_t)payloadSize;
    *reqLen = required;
    return kDL_ERR_NONE;
}

/* Validate the complete prefix and payload before allocating or decoding.
   Reject oversized logical lengths instead of clamping them. */
static DL_ERR UnpackLength(DL_UINT16 field, const DL_ISO8583_FIELD_DEF* def,
                           int customLen, int packedDigits,
                           DL_UINT16* size, const DL_UINT8** cursor,
                           size_t* remaining) {
    size_t prefixSize;
    DL_UINT32 maxCount, logicalSize, payloadSize;
    DL_ERR err;

    err = LengthFormat(def->varLen, &prefixSize, &maxCount);
    if (err || prefixSize > *remaining)
        return kDL_ERR_OTHER;

    if (prefixSize == 0) {
        logicalSize = def->len;
    } else {
        err = DecodeLength(*cursor, prefixSize, maxCount, &logicalSize);
        if (err)
            return err;

        /* Preserve the original inbound conversion for the custom field. */
        if (customLen && field == 48)
            logicalSize *= 2u;

        if (logicalSize > def->len || logicalSize > DL_MAX_UINT16)
            return kDL_ERR_OTHER;
    }

    payloadSize = packedDigits ? (logicalSize / 2u + logicalSize % 2u) : logicalSize;
    if (payloadSize > *remaining - prefixSize)
        return kDL_ERR_OTHER;

    *cursor += prefixSize;
    *remaining -= prefixSize + (size_t)payloadSize;
    *size = (DL_UINT16)logicalSize;
    return kDL_ERR_NONE;
}

/* Keep hexadecimal payloads supported for the customized N/XN fields.
   Reject other characters rather than silently mapping them to a nibble. */
static int HexValue(DL_UINT8 ch) {
    if (ch >= '0' && ch <= '9')
        return ch - '0';
    if (ch >= 'A' && ch <= 'F')
        return ch - 'A' + 10;
    if (ch >= 'a' && ch <= 'f')
        return ch - 'a' + 10;
    return -1;
}

/* Map the existing wire field types to four actual codec implementations.
   This avoids a table of 22 function pointers. */
typedef enum {
    CODEC_INVALID,
    CODEC_HEX,
    CODEC_ASCII,
    CODEC_BINARY,
    CODEC_BITMAP
} CODEC_KIND;

static CODEC_KIND FieldKind(DL_UINT8 type) {
    switch (type) {
    case kDL_ISO8583_N:
    case kDL_ISO8583_XN:
        return CODEC_HEX;

    case kDL_ISO8583_A:
    case kDL_ISO8583_AN:
    case kDL_ISO8583_ANS:
    case kDL_ISO8583_ANSB:
    case kDL_ISO8583_ANP:
        return CODEC_ASCII;

    case kDL_ISO8583_NS:
    case kDL_ISO8583_B:
    case kDL_ISO8583_Z:
        return CODEC_BINARY;

    case kDL_ISO8583_BMP:
        return CODEC_BITMAP;

    default:
        return CODEC_INVALID;
    }
}

/* A decoded nibble is always in the range 0..15. */
static DL_UINT8 HexCharacter(DL_UINT8 nibble) {
    return (DL_UINT8)(nibble < 10u ? '0' + nibble : 'A' + nibble - 10);
}

static DL_ERR PackHex(DL_UINT16 field, const DL_ISO8583_MSG* msg,
                      const DL_ISO8583_FIELD_DEF* def,
                      DL_UINT8** cursor, size_t* remaining) {
    const DL_ISO8583_MSG_FIELD* source = &msg->field[field];
    const DL_UINT8* data = source->ptr;
    DL_UINT8* out = *cursor;
    DL_UINT32 actual = source->len;
    DL_UINT32 required, pairs, padding;
    DL_ERR err = PackLength(field, def, actual, 1, 1, &required,
                            &out, remaining);

    if (err)
        return err;

    /* PackLength already validated actual <= required and the complete span. */
    pairs = actual / 2u;
    padding = (required / 2u + required % 2u) -
              (pairs + actual % 2u);
    if (padding != 0) {
        DL_MEM_memset(out, 0, padding);
        out += padding;
    }

    if (actual % 2u != 0) {
        int digit = HexValue(*data++);
        if (digit < 0)
            return kDL_ERR_OTHER;
        *out++ = (DL_UINT8)digit;
    }

    while (pairs != 0) {
        int hi = HexValue(*data++);
        int lo = HexValue(*data++);
        if (hi < 0 || lo < 0)
            return kDL_ERR_OTHER;
        *out++ = (DL_UINT8)(((unsigned int)hi << 4) | (unsigned int)lo);
        --pairs;
    }

    *cursor = out;
    return kDL_ERR_NONE;
}

static DL_ERR UnpackHex(DL_UINT16 field, DL_ISO8583_MSG* msg,
                        const DL_ISO8583_FIELD_DEF* def,
                        const DL_UINT8** cursor, size_t* remaining) {
    const DL_UINT8* in = *cursor;
    DL_UINT8* out = NULL;
    DL_UINT16 size = 0;
    DL_ERR err = UnpackLength(field, def, 1, 1, &size, &in, remaining);

    if (err)
        return err;

    err = _DL_ISO8583_MSG_AllocField(field, size, msg, &out);
    if (err)
        return err;

    /* Preserve the legacy left-padding-nibble interpretation. */
    if (size % 2u != 0) {
        *out++ = HexCharacter((DL_UINT8)(*in++ & 0x0fu));
        --size;
    }

    size /= 2u;
    while (size != 0) {
        DL_UINT8 packed = *in++;
        *out++ = HexCharacter((DL_UINT8)(packed >> 4));
        *out++ = HexCharacter((DL_UINT8)(packed & 0x0fu));
        --size;
    }

    *out = kDL_ASCII_NULL;
    *cursor = in;
    return kDL_ERR_NONE;
}

/* ASCII and binary fields share the same copy logic. ASCII uses the legacy
   custom count policy and space padding; binary uses byte counts and zeros. */
static DL_ERR PackBytes(DL_UINT16 field, const DL_ISO8583_MSG* msg,
                        const DL_ISO8583_FIELD_DEF* def, int ascii,
                        DL_UINT8** cursor, size_t* remaining) {
    const DL_ISO8583_MSG_FIELD* source = &msg->field[field];
    DL_UINT8* out = *cursor;
    DL_UINT32 actual = source->len;
    DL_UINT32 required;
    DL_ERR err = PackLength(field, def, actual, ascii, 0, &required,
                            &out, remaining);

    if (err)
        return err;

    if (actual != 0)
        DL_MEM_memcpy(out, source->ptr, actual);

    if (required > actual)
        DL_MEM_memset(out + actual, ascii ? kDL_ASCII_SP : 0,
                      required - actual);

    *cursor = out + required;
    return kDL_ERR_NONE;
}

static DL_ERR UnpackBytes(DL_UINT16 field, DL_ISO8583_MSG* msg,
                          const DL_ISO8583_FIELD_DEF* def, int ascii,
                          const DL_UINT8** cursor, size_t* remaining) {
    const DL_UINT8* in = *cursor;
    DL_UINT8* out = NULL;
    DL_UINT16 size = 0;
    DL_ERR err = UnpackLength(field, def, ascii, 0, &size, &in, remaining);

    if (err)
        return err;

    err = _DL_ISO8583_MSG_AllocField(field, size, msg, &out);
    if (err)
        return err;

    if (size != 0)
        DL_MEM_memcpy(out, in, size);

    out[size] = kDL_ASCII_NULL;
    *cursor = in + size;
    return kDL_ERR_NONE;
}

/* The supported wire format uses 8 or 16 bytes, with bit 1 indicating a
   secondary bitmap. Field 65 remains a data field as in the supplied codec. */
static DL_ERR PackBitmap(const DL_ISO8583_MSG* msg, DL_UINT8** cursor,
                         size_t* remaining) {
    DL_UINT8 bitmap[16] = {0};
    size_t bytes = 8;
    DL_UINT16 field;

    for (field = 2; field <= kDL_ISO8583_MAX_FIELD_IDX; ++field) {
        if (msg->field[field].ptr != NULL) {
            unsigned int bit = (unsigned int)field - 1u;
            bitmap[bit / 8u] |= (DL_UINT8)(0x80u >> (bit % 8u));
            if (field > 64)
                bytes = 16;
        }
    }

    if (bytes > *remaining)
        return kDL_ERR_OTHER;

    if (bytes == 16)
        bitmap[0] |= 0x80u;

    DL_MEM_memcpy(*cursor, bitmap, bytes);
    *cursor += bytes;
    *remaining -= bytes;
    return kDL_ERR_NONE;
}

static DL_ERR UnpackBitmap(DL_ISO8583_MSG* msg, const DL_UINT8** cursor,
                           size_t* remaining) {
    const DL_UINT8* bitmap = *cursor;
    size_t bytes = 8;
    DL_UINT16 field;

    if (*remaining < 8u)
        return kDL_ERR_OTHER;

    if ((bitmap[0] & 0x80u) != 0)
        bytes = 16;

    if (bytes > *remaining)
        return kDL_ERR_OTHER;

    for (field = 2; field <= bytes * 8u; ++field) {
        unsigned int bit = (unsigned int)field - 1u;
        if ((bitmap[bit / 8u] & (0x80u >> (bit % 8u))) != 0) {
            if (field > kDL_ISO8583_MAX_FIELD_IDX)
                return kDL_ERR_OTHER;
            msg->field[field].len = 1;
        }
    }

    *cursor += bytes;
    *remaining -= bytes;
    return kDL_ERR_NONE;
}

/* Keep the bounded internal entry points and their signatures. Only the
   private dispatch implementation changes. */
DL_ERR _DL_ISO8583_FIELD_Pack(DL_UINT16 iField, const DL_ISO8583_MSG* iMsg,
                             const DL_ISO8583_HANDLER* iHandler,
                             DL_UINT8** ioPtr, size_t* ioRemaining) {
    const DL_ISO8583_FIELD_DEF* def;
    CODEC_KIND kind;

    if (iMsg == NULL || iHandler == NULL || iHandler->fieldArr == NULL ||
        iField > kDL_ISO8583_MAX_FIELD_IDX || iField >= iHandler->fieldItems ||
        ioPtr == NULL || *ioPtr == NULL || ioRemaining == NULL)
        return kDL_ERR_OTHER;

    def = DL_ISO8583_GetFieldDef(iField, iHandler);
    kind = FieldKind(def->fieldType);

    if (kind == CODEC_INVALID)
        return kDL_ERR_OTHER;
    if (kind == CODEC_BITMAP) {
        if (iField != 1)
            return kDL_ERR_OTHER;
        return PackBitmap(iMsg, ioPtr, ioRemaining);
    }

    if (iMsg->field[iField].ptr == NULL)
        return kDL_ERR_OTHER;

    if (kind == CODEC_HEX)
        return PackHex(iField, iMsg, def, ioPtr, ioRemaining);

    return PackBytes(iField, iMsg, def, kind == CODEC_ASCII,
                     ioPtr, ioRemaining);
}

DL_ERR _DL_ISO8583_FIELD_Unpack(DL_UINT16 iField, DL_ISO8583_MSG* ioMsg,
                               const DL_ISO8583_HANDLER* iHandler,
                               const DL_UINT8** ioPtr, size_t* ioRemaining) {
    const DL_ISO8583_FIELD_DEF* def;
    CODEC_KIND kind;

    if (ioMsg == NULL || iHandler == NULL || iHandler->fieldArr == NULL ||
        iField > kDL_ISO8583_MAX_FIELD_IDX || iField >= iHandler->fieldItems ||
        ioPtr == NULL || *ioPtr == NULL || ioRemaining == NULL)
        return kDL_ERR_OTHER;

    def = DL_ISO8583_GetFieldDef(iField, iHandler);
    kind = FieldKind(def->fieldType);

    if (kind == CODEC_INVALID)
        return kDL_ERR_OTHER;
    if (kind == CODEC_BITMAP) {
        if (iField != 1)
            return kDL_ERR_OTHER;
        return UnpackBitmap(ioMsg, ioPtr, ioRemaining);
    }

    if (kind == CODEC_HEX)
        return UnpackHex(iField, ioMsg, def, ioPtr, ioRemaining);

    return UnpackBytes(iField, ioMsg, def, kind == CODEC_ASCII,
                       ioPtr, ioRemaining);
}

/******************************************************************************/
