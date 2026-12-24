#include "iso8583.h"
#include "oscar/dl_iso8583.h"
#include "oscar/dl_iso8583_defs_1993.h"
#include "sys/sys.h"
#include "common.h"
#include "logger.h"
#include "error.h"
#include "utility/utility.h"

#define USE_DUMP 0

/* Existing transport format: two-byte length followed by five-byte TPDU. */
#define ISO_LENGTH_PREFIX_SIZE 2u
#define ISO_TPDU_SIZE 5u
#define ISO_FRAME_HEADER_SIZE (ISO_LENGTH_PREFIX_SIZE + ISO_TPDU_SIZE)

static Iso8583* __iso8583;

#define SELF Iso8583* self = __iso8583

/* ================= Iso8583 Methods ================= */

static void init(void) {
    SELF;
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

IsoStatus_t setStr(uint16_t field, const void* data) {
    RETURN_VALUE_IF_NULL(data, ;, ISO_ERR_INPUT);
    SELF;
    if (field == 0 || field > ISO_MAX_FIELDS)
        return ISO_ERR_INVALID_FIELD;

    if (DL_ISO8583_MSG_SetField_Str(field, (const uint8_t*)data, &self->msg) !=
        0)
        return ISO_ERR_PACK;

    return ISO_OK;
}

IsoStatus_t setBin(uint16_t field, const void* data, size_t len) {
    RETURN_VALUE_IF_NULL(data, ;, ISO_ERR_INPUT);
    SELF;
    if (field == 0 || field > ISO_MAX_FIELDS)
        return ISO_ERR_INVALID_FIELD;

    if (len > DL_MAX_UINT16)
        return ISO_ERR_FEILD_TOO_LONG;
    if (DL_ISO8583_MSG_SetField_Bin(field, (const uint8_t*)data,
                                    (DL_UINT16)len, &self->msg) != 0)
        return ISO_ERR_PACK;

    return ISO_OK;
}

IsoStatus_t getStr(uint16_t field, void* out) {
    RETURN_VALUE_IF_NULL(out, ;, ISO_ERR_INPUT);
    SELF;

    int res = DL_ISO8583_MSG_HaveField(field, &self->msg);
    RETURN_VALUE_IF_NOT((res == 1), true, ;, ISO_ERR_FIELD_NOT_EXIST);

    uint8_t* ptr  = NULL;
    uint16_t flen = 0;

    int rc;

    rc   = DL_ISO8583_MSG_GetField_Str(field, &self->msg, &ptr);
    flen = strlen((char*)ptr);

    RETURN_VALUE_IF_NOT(rc, 0, ;, ISO_ERR_INVALID_FIELD);

    memcpy(out, ptr, flen);
    return ISO_OK;
}

IsoStatus_t getBin(uint16_t field, void* out, size_t* len) {
    RETURN_VALUE_IF_NULL(out, ;, ISO_ERR_INPUT);
    RETURN_VALUE_IF_NULL(len, ;, ISO_ERR_INPUT);
    SELF;
    uint8_t* ptr  = NULL;
    uint16_t flen = 0;
    int      rc;

    rc = DL_ISO8583_MSG_GetField_Bin(field, &self->msg, &ptr, &flen);

    RETURN_VALUE_IF_NOT(rc, 0, ;, ISO_ERR_INVALID_FIELD);
    RETURN_VALUE_IF_NOT(
        (*len > flen), true,
        LOG_ERROR("expcted length = %u, provided length = %u", flen, *len),
        ISO_ERR_BUFFER_TOO_SMALL);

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

static IsoStatus_t addHeader(uint8_t* buffer, const uint8_t* packedData,
                             size_t* packedLen, IsoHeaderData_t* hd) {
    RETURN_VALUE_IF_NULL(buffer, ;, ISO_ERR_INPUT);
    RETURN_VALUE_IF_NULL(packedData, ;, ISO_ERR_INPUT);
    RETURN_VALUE_IF_NULL(packedLen, ;, ISO_ERR_INPUT);
    RETURN_VALUE_IF_NULL(hd, ;, ISO_ERR_INPUT);
    /* create heaer */
    DEFINE_STRING(nii, 2);
    memcpy(nii, (unsigned char*)&hd->nii, 2);
    buffer[2] = 0x60;
    buffer[3] = nii[1]; // 0x01;
    buffer[4] = nii[0]; // 0x18;
    buffer[5] = 0x00;
    buffer[6] = 0x00;
    memcpy(buffer + 7, packedData, *packedLen);
    *packedLen += 5;

    buffer[0] = *packedLen / 256;
    buffer[1] = *packedLen % 256;
    *packedLen += 2;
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
    self->getBin    = getBin;
    self->getStr    = getStr;
    self->pack      = pack;
    self->parse     = parse;
    self->addHeader = addHeader;
    init();
}

Iso8583* iso8583() {
    CALL_ONCE(__iso8583 = MEM_ALLOC(sizeof(Iso8583));
              OOP_CALL_CTOR(Iso8583, __iso8583););
    return __iso8583;
}