#include "iso8583.h"
#include "oscar/dl_iso8583.h"
#include "sys/sys.h"
#include "common.h"
#include "logger.h"
#include "error.h"
#include "utility/utility.h"

#define USE_DUMP 0

static Iso8583* __iso8583;

#define SELF Iso8583* self = __iso8583

/* ================= Iso8583 Methods ================= */

static void init(void) {
    SELF;
    DL_ISO8583_DEFS_1993_GetHandler(&self->handler);
    DL_ISO8583_MSG_Init(NULL, 0, &self->msg);
}

static void reset() {
    SELF;
    DL_ISO8583_MSG_Free(&self->msg);
    DL_ISO8583_MSG_Init(NULL, 0, &self->msg);

    memset(self->mti, 0, sizeof(self->mti));
}

static void destroy() {
    SELF;
    DL_ISO8583_MSG_Free(&self->msg);
}

/* ===== MTI ===== */

static IsoStatus_t setMTI(const char* mti) {
    RETURN_VALUE_IF_NULL(mti, ;, ISO_ERR_INPUT);
    SELF;
    if (!mti || strlen(mti) != 4)
        return ISO_ERR_INVALID_FIELD;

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

    if (DL_ISO8583_MSG_SetField_Bin(field, (const uint8_t*)data, len,
                                    &self->msg) != 0)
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

IsoStatus_t pack(const uint8_t* data, size_t* outlen) {
    SELF;
    RETURN_VALUE_IF_NULL(data, ;, ISO_ERR_INPUT);
    RETURN_VALUE_IF_NULL(outlen, ;, ISO_ERR_INPUT);
    if (self->mti[0] == 0)
        return ISO_ERR_PACK;

    RETURN_VALUE_IF_NOT(
        DL_ISO8583_MSG_SetField_Str(0, (const uint8_t*)self->mti, &self->msg),
        0,
        ;, ISO_ERR_PACK);

    int out_len = 0;
    RETURN_VALUE_IF_NOT(
        DL_ISO8583_MSG_Pack(&self->handler, &self->msg, data, &out_len), 0, ;
        , ISO_ERR_PACK);

    *outlen = out_len;

#ifdef USE_DUMP
    dump(&self->handler, &self->msg);
#endif
    return ISO_OK;
}

/* ===== PARSE ===== */

static IsoStatus_t parse(const uint8_t* data, size_t len) {
    SELF;

    reset();

    const size_t lengthSize      = 2u;
    const size_t headerSize      = 5u;
    const size_t frameHeaderSize = lengthSize + headerSize;

    if (!data || len < frameHeaderSize)
        return ISO_ERR_INPUT;

    size_t declaredSize = ((size_t)data[0] << 8u) | data[1];

    if (declaredSize <= headerSize || declaredSize != len - lengthSize)
        return ISO_ERR_LENGTH_MISMATCH;

    size_t packedSize = declaredSize - headerSize;

    DL_UINT8 packBufTemp[2048] = {0};

    if (packedSize > sizeof(packBufTemp))
        return ISO_ERR_BUFFER_TOO_SMALL;

    memcpy(packBufTemp, data + frameHeaderSize, packedSize);

    if (DL_ISO8583_MSG_Unpack(&self->handler, packBufTemp, packedSize,
                              &self->msg) != 0) {
        goto parseFailed;
    }

    uint8_t* ptr = NULL;

    if (DL_ISO8583_MSG_GetField_Str(0, &self->msg, &ptr) != 0 || !ptr ||
        strlen((const char*)ptr) != 4u) {
        goto parseFailed;
    }

    for (size_t i = 0; i < 4u; ++i) {
        if (ptr[i] < '0' || ptr[i] > '9')
            goto parseFailed;
    }

    memcpy(self->mti, ptr, 4u);
    self->mti[4] = '\0';

    return ISO_OK;

parseFailed:
    reset();
    return ISO_ERR_PARSE;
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