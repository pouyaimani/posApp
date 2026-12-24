#include "iso8583.h"
#include "isoFieldView.h"
#include "oscar/dl_iso8583.h"
#include "oscar/dl_iso8583_defs_1993.h"
#include "sys/sys.h"
#include "common.h"
#include "logger.h"
#include "error.h"
#include "utility/utility.h"

#define USE_DUMP 0

/* The singleton has permanent lifetime; no fallible heap allocation. */
static Iso8583 instance;
static Iso8583* __iso8583;

#define SELF Iso8583* self = __iso8583

/* ================= Iso8583 Methods ================= */

static void init(void) {
    SELF;
    /* Static storage is initially zeroed. Repeated init also releases
       previously owned fields rather than abandoning them. */
    if (self->handler.fieldArr != NULL)
        DL_ISO8583_MSG_Free(&self->msg);
    DL_ISO8583_DEFS_1993_GetHandler(&self->handler);
    DL_ISO8583_MSG_Init(NULL, 0, &self->msg);
    memset(self->mti, 0, sizeof(self->mti));
}

static void reset(void) {
    SELF;
    DL_ISO8583_MSG_Reset(&self->msg);

    memset(self->mti, 0, sizeof(self->mti));
}

static void destroy(void) {
    SELF;
    DL_ISO8583_MSG_Free(&self->msg);
    memset(self->mti, 0, sizeof(self->mti));
}

/* ===== MTI ===== */

static bool isValidMTI(const uint8_t* mti, size_t len) {
    if (!mti || len != 4u)
        return false;
    for (size_t i = 0; i < len; ++i) {
        if (mti[i] < '0' || mti[i] > '9')
            return false;
    }
    return true;
}

static IsoStatus_t setMTI(const char* mti) {
    RETURN_VALUE_IF_NULL(mti, ;, ISO_ERR_INPUT);
    SELF;
    if (strlen(mti) != 4u)
        return ISO_ERR_INVALID_FIELD;
    if (!isValidMTI((const uint8_t*)mti, 4u))
        return ISO_ERR_INVALID_FORMAT;

    memcpy(self->mti, mti, 4);
    self->mti[4] = '\0';

    return ISO_OK;
}

static const char* getMTI(void) { return __iso8583->mti; }

/* ===== Fields ===== */

/* Use the active profile to reject nonexistent and structural fields. */
static const DL_ISO8583_FIELD_DEF* dataFieldDef(const Iso8583* self,
                                                uint16_t field) {
    if (field < 2u || field > ISO_MAX_FIELDS ||
        !self->handler.fieldArr || field >= self->handler.fieldItems)
        return NULL;
    const DL_ISO8583_FIELD_DEF* def =
        DL_ISO8583_GetFieldDef(field, &self->handler);
    if (def->fieldType > kDL_ISO8583_Z)
        return NULL;
    return def;
}

/* Source lengths are stored in the library's existing logical units.
   Keep the supplied profile's outbound extra pad nibble for field 35.
   Prefix/parity and character validation remain the codec's responsibility. */
static size_t fieldSourceLimit(uint16_t field,
                               const DL_ISO8583_FIELD_DEF* def) {
    size_t maxLen = def->len;
    if (field == ELEMENT_TRACK2 && def->varLen == kDL_ISO8583_LLVAR &&
        (def->fieldType == kDL_ISO8583_N || def->fieldType == kDL_ISO8583_XN) &&
        maxLen < DL_MAX_UINT16)
        ++maxLen;
    return maxLen;
}

IsoStatus_t setBin(uint16_t field, const void* data, size_t len) {
    SELF;
    if (!data)
        return ISO_ERR_INPUT;
    const DL_ISO8583_FIELD_DEF* def = dataFieldDef(self, field);
    if (!def)
        return ISO_ERR_INVALID_FIELD;
    if (len > DL_MAX_UINT16 || len > fieldSourceLimit(field, def))
        return ISO_ERR_FEILD_TOO_LONG;

    if (DL_ISO8583_MSG_SetField_Bin(field, (const uint8_t*)data,
                                    (DL_UINT16)len, &self->msg) != kDL_ERR_NONE)
        return ISO_ERR_PACK;
    return ISO_OK;
}

IsoStatus_t setStr(uint16_t field, const void* data) {
    SELF;
    const uint8_t* text = data;
    if (!text)
        return ISO_ERR_INPUT;
    const DL_ISO8583_FIELD_DEF* def = dataFieldDef(self, field);
    if (!def)
        return ISO_ERR_INVALID_FIELD;

    /* Legacy valid C-string callers need not scan past the field limit. */
    size_t limit = fieldSourceLimit(field, def);
    size_t len = 0;
    while (len < limit && text[len] != 0)
        ++len;
    if (text[len] != 0)
        return ISO_ERR_FEILD_TOO_LONG;
    return setBin(field, data, len);
}

static IsoStatus_t setStrBounded(uint16_t field, const void* data,
                                 size_t capacity) {
    SELF;
    const uint8_t* text = data;
    if (!text || capacity == 0u)
        return ISO_ERR_INPUT;
    const DL_ISO8583_FIELD_DEF* def = dataFieldDef(self, field);
    if (!def)
        return ISO_ERR_INVALID_FIELD;

    const size_t limit = fieldSourceLimit(field, def);
    for (size_t i = 0; i < capacity; ++i) {
        if (text[i] == 0)
            return setBin(field, data, i);
        if (i == limit)
            return ISO_ERR_FEILD_TOO_LONG;
    }
    /* A NUL terminator must be present in the caller's readable span. */
    return ISO_ERR_INVALID_FORMAT;
}

static IsoStatus_t fieldData(const Iso8583* self, uint16_t field,
                             DL_UINT8** ptr, DL_UINT16* flen) {
    if (!dataFieldDef(self, field))
        return ISO_ERR_INVALID_FIELD;
    if (DL_ISO8583_MSG_GetField_Bin(field, &self->msg, ptr, flen)
            != kDL_ERR_NONE)
        return ISO_ERR_FIELD_NOT_EXIST;
    return ISO_OK;
}

IsoStatus_t isoGetFieldView(const Iso8583* iso, uint16_t field, IsoFieldView* view) {
    if (!view)
        return ISO_ERR_INPUT;
    *view = (IsoFieldView){0};
    if (!iso)
        return ISO_ERR_INPUT;
    DL_UINT8* ptr = NULL;
    DL_UINT16 length = 0;
    IsoStatus_t status = fieldData(iso, field, &ptr, &length);
    if (status != ISO_OK)
        return status;
    view->data = ptr;
    view->length = (size_t)length;
    return ISO_OK;
}

IsoStatus_t getStr(uint16_t field, void* out, size_t capacity) {
    SELF;
    DL_UINT8* ptr = NULL;
    DL_UINT16 flen = 0;
    IsoStatus_t status;
    if (!out)
        return ISO_ERR_INPUT;
    if (capacity == 0u)
        return ISO_ERR_BUFFER_TOO_SMALL;

    ((uint8_t*)out)[0] = 0;
    status = fieldData(self, field, &ptr, &flen);
    if (status != ISO_OK)
        return status;
    /* Check space including NUL, without adding one to an unchecked length. */
    if ((size_t)flen >= capacity)
        return ISO_ERR_BUFFER_TOO_SMALL;
    if (memchr(ptr, 0, flen) != NULL)
        return ISO_ERR_INVALID_FORMAT;

    if (flen != 0u)
        memcpy(out, ptr, flen);
    ((uint8_t*)out)[flen] = 0;
    return ISO_OK;
}

IsoStatus_t getBin(uint16_t field, void* out, size_t* len) {
    SELF;
    DL_UINT8* ptr = NULL;
    DL_UINT16 flen = 0;
    IsoStatus_t status;
    if (!len)
        return ISO_ERR_INPUT;
    size_t capacity = *len;
    *len = 0;
    if (!out)
        return ISO_ERR_INPUT;

    status = fieldData(self, field, &ptr, &flen);
    if (status != ISO_OK)
        return status;
    if ((size_t)flen > capacity) {
        LOG_ERROR("expcted length = %lu, provided length = %lu",
                  (unsigned long)flen, (unsigned long)capacity);
        return ISO_ERR_BUFFER_TOO_SMALL;
    }

    if (flen != 0u)
        memcpy(out, ptr, flen);
    *len = flen;
    return ISO_OK;
}

#ifdef USE_DUMP

void dump(const DL_ISO8583_HANDLER* iHandler, const DL_ISO8583_MSG* iMsg) {
    DL_UINT16 i;
    size_t    lineSize = 512;
    DEFINE_STRING_HEAP(line, lineSize);

    LOG_ISO("--------------- ISO8583 MSG DUMP ---------------");
    LOG_ISO("--------------- Fields count  = %d ---------------",
            iHandler->fieldItems);
    uint16_t fieldCnt = iHandler->fieldItems;
    for (i = 0; i < fieldCnt; i++) {
        if (iMsg->field[i].ptr != NULL) {
            RESET_STRING_HEAP(line, lineSize);
            snprintf(line, lineSize, "[%03d] [%03d] %.*s", (int)i,
                     (int)iMsg->field[i].len, (int)iMsg->field[i].len,
                     iMsg->field[i].ptr);

            LOG_ISO(line);
        }
    }

    MEM_FREE(line);

    LOG_ISO("------------------------------------------------");
}

void dumpRaw(const uint8_t* data, size_t len) {
    char   line[128];
    size_t pos;

    LOG_ISO("---------- ISO8583 RAW DUMP (%u bytes) ----------", (unsigned)len);

    for (size_t i = 0; i < len; i += 16) {
        pos = 0;

        for (size_t j = 0; j < 16 && (i + j) < len; j++) {
            pos +=
                snprintf(line + pos, sizeof(line) - pos, "%02X ", data[i + j]);
        }

        LOG_ISO("%s", line);
    }

    LOG_ISO("------------------------------------------------");
}

#endif

static IsoStatus_t addHeader(uint8_t* buffer, size_t capacity,
                             const uint8_t* packedData, size_t* packedLen,
                             const IsoHeaderData_t* hd) {
    size_t payloadLen, declaredLen;
    uint16_t nii;

    if (!packedLen)
        return ISO_ERR_INPUT;
    payloadLen = *packedLen;
    *packedLen = 0;
    if (!buffer || !packedData || !hd)
        return ISO_ERR_INPUT;
    if (payloadLen == 0u ||
        payloadLen > (size_t)UINT16_MAX - ISO_TPDU_SIZE)
        return ISO_ERR_LENGTH_MISMATCH;
    /* Check space without overflowing size_t. No destination writes on
       validation failure. */
    if (capacity < ISO_FRAME_HEADER_SIZE ||
        payloadLen > capacity - ISO_FRAME_HEADER_SIZE)
        return ISO_ERR_BUFFER_TOO_SMALL;

    declaredLen = payloadLen + ISO_TPDU_SIZE;
    nii = hd->nii;

    /* Support a separate payload or in-place framing. Move the payload
       before writing the header, so overlapping ranges are safe. */
    if (packedData != buffer + ISO_FRAME_HEADER_SIZE)
        memmove(buffer + ISO_FRAME_HEADER_SIZE, packedData, payloadLen);

    buffer[0] = (uint8_t)(declaredLen >> 8u);
    buffer[1] = (uint8_t)(declaredLen & 0xffu);
    buffer[2] = 0x60u;
    buffer[3] = (uint8_t)(nii >> 8u);
    buffer[4] = (uint8_t)(nii & 0xffu);
    buffer[5] = 0x00u;
    buffer[6] = 0x00u;
    *packedLen = payloadLen + ISO_FRAME_HEADER_SIZE;

#if USE_DUMP
    dumpRaw(buffer, *packedLen);
#endif
    return ISO_OK;
}

/* ===== PACK ===== */

IsoStatus_t pack(uint8_t* data, size_t capacity, size_t* outlen) {
    SELF;
    DL_UINT16 out_len = 0;
    if (!outlen)
        return ISO_ERR_INPUT;
    *outlen = 0;
    if (!data)
        return ISO_ERR_INPUT;
    if (capacity == 0u)
        return ISO_ERR_BUFFER_TOO_SMALL;
    if (!isValidMTI((const uint8_t*)self->mti, 4u))
        return ISO_ERR_PACK;

    if (DL_ISO8583_MSG_SetField_Bin(0, (const uint8_t*)self->mti,
                                   4u, &self->msg) != kDL_ERR_NONE)
        return ISO_ERR_PACK;

    if (DL_ISO8583_MSG_PackBounded(&self->handler, &self->msg, data,
                                   capacity, &out_len) != kDL_ERR_NONE)
        return ISO_ERR_PACK;

    *outlen = (size_t)out_len;

#ifdef USE_DUMP
    dump(&self->handler, &self->msg);
#endif
    return ISO_OK;
}

/* ===== COMPLETE FRAME ===== */

static IsoStatus_t packFrame(uint8_t* buffer, size_t capacity,
                             size_t* outlen, const IsoHeaderData_t* hd) {
    size_t payloadCapacity, payloadLen = 0;
    IsoStatus_t status;

    if (!outlen)
        return ISO_ERR_INPUT;
    *outlen = 0;
    if (!buffer || !hd)
        return ISO_ERR_INPUT;
    if (capacity <= ISO_FRAME_HEADER_SIZE)
        return ISO_ERR_BUFFER_TOO_SMALL;

    payloadCapacity = capacity - ISO_FRAME_HEADER_SIZE;
    if (payloadCapacity > ISO_MAX_BUFFER)
        payloadCapacity = ISO_MAX_BUFFER;
    if (payloadCapacity > (size_t)UINT16_MAX - ISO_TPDU_SIZE)
        payloadCapacity = (size_t)UINT16_MAX - ISO_TPDU_SIZE;

    status = pack(buffer + ISO_FRAME_HEADER_SIZE, payloadCapacity,
                  &payloadLen);
    if (status != ISO_OK)
        return status;

    status = addHeader(buffer, capacity, buffer + ISO_FRAME_HEADER_SIZE,
                       &payloadLen, hd);
    if (status == ISO_OK)
        *outlen = payloadLen;
    return status;
}

/* ===== PARSE ===== */

IsoStatus_t parse(const uint8_t* data, size_t len) {
    SELF;
    size_t declaredSize, payloadSize;
    DL_UINT8* ptr = NULL;
    DL_UINT16 fieldLen = 0;

    /* A failed receive must not leave the previous transaction visible. */
    reset();
    if (!data)
        return ISO_ERR_INPUT;
    if (len < ISO_FRAME_HEADER_SIZE)
        return ISO_ERR_LENGTH_MISMATCH;

#ifdef USE_DUMP
    dumpRaw(data, len);
#endif
    declaredSize = ((size_t)data[0] << 8u) | (size_t)data[1];
    if (declaredSize < ISO_TPDU_SIZE ||
        declaredSize != len - ISO_LENGTH_PREFIX_SIZE)
        return ISO_ERR_LENGTH_MISMATCH;

    payloadSize = declaredSize - ISO_TPDU_SIZE;
    if (payloadSize == 0u || payloadSize > DL_MAX_UINT16)
        return ISO_ERR_LENGTH_MISMATCH;

    /* The library consumes one complete message and rolls back on error.
       Decode in place without the legacy temporary receive buffer. */
    if (DL_ISO8583_MSG_Unpack(&self->handler, data + ISO_FRAME_HEADER_SIZE,
                              (DL_UINT16)payloadSize, &self->msg)
        != kDL_ERR_NONE) {
        reset();
        return ISO_ERR_PARSE;
    }

    if (DL_ISO8583_MSG_GetField_Bin(0, &self->msg, &ptr, &fieldLen)
            != kDL_ERR_NONE ||
        !isValidMTI(ptr, fieldLen)) {
        reset();
        return ISO_ERR_PARSE;
    }

    memcpy(self->mti, ptr, 4u);
    self->mti[4] = '\0';

#ifdef USE_DUMP
    dump(&self->handler, &self->msg);
#endif
    return ISO_OK;
}

OOP_CTOR(Iso8583) {
    self->init      = init;
    self->destroy   = destroy;
    self->reset     = reset;
    self->setMTI    = setMTI;
    self->getMTI    = getMTI;
    self->setBin    = setBin;
    self->setStr    = setStr;
    self->setStrBounded = setStrBounded;
    self->getBin    = getBin;
    self->getStr    = getStr;
    self->pack      = pack;
    self->parse     = parse;
    self->addHeader = addHeader;
    self->packFrame = packFrame;
    init();
}

Iso8583* iso8583(void) {
    CALL_ONCE(__iso8583 = &instance;
              OOP_CALL_CTOR(Iso8583, __iso8583););
    return __iso8583;
}