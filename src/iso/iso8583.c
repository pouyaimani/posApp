/* Application trace revision (diagnostics only): OSCAR adaptation: singleton, bounded field storage, transport framing and
 * borrowed views. The message owns field data; packet buffers belong to the
 * caller.
 * Define ISO8583_TRACE_ENABLED=1 for metadata-only control-flow tracing.
 */
#include "iso8583.h"
#include "isoTrace.h"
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

/* Contract: Initialize the singleton with the current OSCAR profile. Reinitialization
 * releases previously owned fields before resetting metadata; it does not
 * allocate the singleton itself.
 */
static void init(void) {
    ISO_TRACE_ENTER();
    SELF;
    /* Static storage is initially zeroed. Repeated init also releases
       previously owned fields rather than abandoning them. */
    if (self->handler.fieldArr != NULL)
        DL_ISO8583_MSG_Free(&self->msg);
    DL_ISO8583_DEFS_1993_GetHandler(&self->handler);
    DL_ISO8583_MSG_Init(NULL, 0, &self->msg);
    memset(self->mti, 0, sizeof(self->mti));
    ISO_TRACE_LEAVE();
}

/* Contract: Release/reset message-owned field storage and clear the wrapper MTI. All
 * borrowed field views become invalid; the separate request-correlation
 * snapshot is not affected.
 */
static void reset(void) {
    ISO_TRACE_ENTER();
    SELF;
    DL_ISO8583_MSG_Reset(&self->msg);

    memset(self->mti, 0, sizeof(self->mti));
    ISO_TRACE_LEAVE();
}

/* Contract: Free message-owned storage and clear MTI, without freeing the statically
 * allocated wrapper. Borrowed field data must not survive this operation.
 */
static void destroy(void) {
    ISO_TRACE_ENTER();
    SELF;
    DL_ISO8583_MSG_Free(&self->msg);
    memset(self->mti, 0, sizeof(self->mti));
    ISO_TRACE_LEAVE();
}

/* ===== MTI ===== */

/* Contract: Check an exactly four-byte MTI span without relying on a terminator. All
 * four bytes must be decimal digits.
 */
static bool isValidMTI(const uint8_t* mti, size_t len) {
    ISO_TRACE_ENTER();
    if (!mti || len != 4u)
        ISO_TRACE_RETURN_BOOL(bool, (false));
    for (size_t i = 0; i < len; ++i) {
        if (mti[i] < '0' || mti[i] > '9')
            ISO_TRACE_RETURN_BOOL(bool, (false));
    }
    ISO_TRACE_RETURN_BOOL(bool, (true));
}

/* Contract: Validate the caller-owned terminated MTI then copy four digits into wrapper
 * storage. On rejection do not change the stored MTI.
 */
static IsoStatus_t setMTI(const char* mti) {
    ISO_TRACE_ENTER();
    RETURN_VALUE_IF_NULL(mti, ISO_TRACE_GUARD_STATUS(ISO_ERR_INPUT), ISO_ERR_INPUT);
    SELF;
    if (strlen(mti) != 4u)
        ISO_TRACE_RETURN_STATUS(IsoStatus_t, (ISO_ERR_INVALID_FIELD));
    if (!isValidMTI((const uint8_t*)mti, 4u))
        ISO_TRACE_RETURN_STATUS(IsoStatus_t, (ISO_ERR_INVALID_FORMAT));

    memcpy(self->mti, mti, 4);
    self->mti[4] = '\0';

    ISO_TRACE_RETURN_STATUS(IsoStatus_t, (ISO_OK));
}

/* Contract: Borrow the wrapper-owned, terminated MTI string. Do not free, modify or
 * retain it across message mutation or reset.
 */
static const char* getMTI(void) {
    ISO_TRACE_ENTER();
    ISO_TRACE_RETURN(const char*, (__iso8583->mti));
}

/* ===== Fields ===== */

/* Use the active profile to reject nonexistent and structural fields. */
/* Contract: Resolve a data-element definition using the active profile. Reject reserved
 * structural positions and unsupported indices before accessing the field
 * table.
 */
static const DL_ISO8583_FIELD_DEF* dataFieldDef(const Iso8583* self,
                                                uint16_t field) {
    ISO_TRACE_ENTER();
    if (field < 2u || field > ISO_MAX_FIELDS ||
        !self->handler.fieldArr || field >= self->handler.fieldItems)
        ISO_TRACE_RETURN(const DL_ISO8583_FIELD_DEF*, (NULL));
    const DL_ISO8583_FIELD_DEF* def =
        DL_ISO8583_GetFieldDef(field, &self->handler);
    if (def->fieldType > kDL_ISO8583_Z)
        ISO_TRACE_RETURN(const DL_ISO8583_FIELD_DEF*, (NULL));
    ISO_TRACE_RETURN(const DL_ISO8583_FIELD_DEF*, (def));
}

/* Source lengths are stored in the library's existing logical units.
   Keep the supplied profile's outbound extra pad nibble for field 35.
   Prefix/parity and character validation remain the codec's responsibility. */
/* Contract: Return the allowed stored source length in the profile units, preserving the
 * existing special source-padding convention for DE35. The codec performs
 * final wire validation.
 */
static size_t fieldSourceLimit(uint16_t field,
                               const DL_ISO8583_FIELD_DEF* def) {
    ISO_TRACE_ENTER();
    size_t maxLen = def->len;
    if (field == ELEMENT_TRACK2 && def->varLen == kDL_ISO8583_LLVAR &&
        (def->fieldType == kDL_ISO8583_N || def->fieldType == kDL_ISO8583_XN) &&
        maxLen < DL_MAX_UINT16)
        ++maxLen;
    ISO_TRACE_RETURN(size_t, (maxLen));
}

/* Contract: Store exactly the supplied span in library-owned message storage. Check the
 * active profile, field length and allocation result. Binary data need not be
 * terminated.
 */
IsoStatus_t setBin(uint16_t field, const void* data, size_t len) {
    ISO_TRACE_ENTER();
    SELF;
    if (!data)
        ISO_TRACE_RETURN_STATUS(IsoStatus_t, (ISO_ERR_INPUT));
    const DL_ISO8583_FIELD_DEF* def = dataFieldDef(self, field);
    if (!def)
        ISO_TRACE_RETURN_STATUS(IsoStatus_t, (ISO_ERR_INVALID_FIELD));
    if (len > DL_MAX_UINT16 || len > fieldSourceLimit(field, def))
        ISO_TRACE_RETURN_STATUS(IsoStatus_t, (ISO_ERR_FEILD_TOO_LONG));

    if (DL_ISO8583_MSG_SetField_Bin(field, (const uint8_t*)data,
                                    (DL_UINT16)len, &self->msg) != kDL_ERR_NONE)
        ISO_TRACE_RETURN_STATUS(IsoStatus_t, (ISO_ERR_PACK));
    ISO_TRACE_RETURN_STATUS(IsoStatus_t, (ISO_OK));
}

/* Contract: Compatibility setter for a valid terminated source string. Scan only to the
 * current field limit; prefer setStrBounded for fixed application arrays.
 */
IsoStatus_t setStr(uint16_t field, const void* data) {
    ISO_TRACE_ENTER();
    SELF;
    const uint8_t* text = data;
    if (!text)
        ISO_TRACE_RETURN_STATUS(IsoStatus_t, (ISO_ERR_INPUT));
    const DL_ISO8583_FIELD_DEF* def = dataFieldDef(self, field);
    if (!def)
        ISO_TRACE_RETURN_STATUS(IsoStatus_t, (ISO_ERR_INVALID_FIELD));

    /* Legacy valid C-string callers need not scan past the field limit. */
    size_t limit = fieldSourceLimit(field, def);
    size_t len = 0;
    while (len < limit && text[len] != 0)
        ++len;
    if (text[len] != 0)
        ISO_TRACE_RETURN_STATUS(IsoStatus_t, (ISO_ERR_FEILD_TOO_LONG));
    ISO_TRACE_RETURN_STATUS(IsoStatus_t, (setBin(field, data, len)));
}

/* Contract: Find a terminator within the actual readable capacity and field limit; never
 * store the terminator. Delegate allocation and replacement to the binary
 * setter.
 */
static IsoStatus_t setStrBounded(uint16_t field, const void* data,
                                 size_t capacity) {
    ISO_TRACE_ENTER();
    SELF;
    const uint8_t* text = data;
    if (!text || capacity == 0u)
        ISO_TRACE_RETURN_STATUS(IsoStatus_t, (ISO_ERR_INPUT));
    const DL_ISO8583_FIELD_DEF* def = dataFieldDef(self, field);
    if (!def)
        ISO_TRACE_RETURN_STATUS(IsoStatus_t, (ISO_ERR_INVALID_FIELD));

    const size_t limit = fieldSourceLimit(field, def);
    for (size_t i = 0; i < capacity; ++i) {
        if (text[i] == 0)
            ISO_TRACE_RETURN_STATUS(IsoStatus_t, (setBin(field, data, i)));
        if (i == limit)
            ISO_TRACE_RETURN_STATUS(IsoStatus_t, (ISO_ERR_FEILD_TOO_LONG));
    }
    /* A NUL terminator must be present in the caller's readable span. */
    ISO_TRACE_RETURN_STATUS(IsoStatus_t, (ISO_ERR_INVALID_FORMAT));
}

/* Contract: Internal accessor for the actual stored field span. Distinguish invalid
 * field from nonexistent field. The pointer is borrowed from the current
 * message.
 */
static IsoStatus_t fieldData(const Iso8583* self, uint16_t field,
                             DL_UINT8** ptr, DL_UINT16* flen) {
    ISO_TRACE_ENTER();
    if (!dataFieldDef(self, field))
        ISO_TRACE_RETURN_STATUS(IsoStatus_t, (ISO_ERR_INVALID_FIELD));
    if (DL_ISO8583_MSG_GetField_Bin(field, &self->msg, ptr, flen)
            != kDL_ERR_NONE)
        ISO_TRACE_RETURN_STATUS(IsoStatus_t, (ISO_ERR_FIELD_NOT_EXIST));
    ISO_TRACE_RETURN_STATUS(IsoStatus_t, (ISO_OK));
}

/* Contract: Expose a read-only pointer and exact length without allocation. Clear the
 * result on failure. Consume before any message mutation, parse, reset or
 * reentrant access.
 */
IsoStatus_t isoGetFieldView(const Iso8583* iso, uint16_t field, IsoFieldView* view) {
    ISO_TRACE_ENTER();
    if (!view)
        ISO_TRACE_RETURN_STATUS(IsoStatus_t, (ISO_ERR_INPUT));
    *view = (IsoFieldView){0};
    if (!iso)
        ISO_TRACE_RETURN_STATUS(IsoStatus_t, (ISO_ERR_INPUT));
    DL_UINT8* ptr = NULL;
    DL_UINT16 length = 0;
    IsoStatus_t status = fieldData(iso, field, &ptr, &length);
    if (status != ISO_OK)
        ISO_TRACE_RETURN_STATUS(IsoStatus_t, (status));
    view->data = ptr;
    view->length = (size_t)length;
    ISO_TRACE_RETURN_STATUS(IsoStatus_t, (ISO_OK));
}

/* Contract: Copy a stored field as text only if destination capacity includes the
 * terminator and the source has no embedded NUL. Clear valid output on
 * failure.
 */
IsoStatus_t getStr(uint16_t field, void* out, size_t capacity) {
    ISO_TRACE_ENTER();
    SELF;
    DL_UINT8* ptr = NULL;
    DL_UINT16 flen = 0;
    IsoStatus_t status;
    if (!out)
        ISO_TRACE_RETURN_STATUS(IsoStatus_t, (ISO_ERR_INPUT));
    if (capacity == 0u)
        ISO_TRACE_RETURN_STATUS(IsoStatus_t, (ISO_ERR_BUFFER_TOO_SMALL));

    ((uint8_t*)out)[0] = 0;
    status = fieldData(self, field, &ptr, &flen);
    if (status != ISO_OK)
        ISO_TRACE_RETURN_STATUS(IsoStatus_t, (status));
    /* Check space including NUL, without adding one to an unchecked length. */
    if ((size_t)flen >= capacity)
        ISO_TRACE_RETURN_STATUS(IsoStatus_t, (ISO_ERR_BUFFER_TOO_SMALL));
    if (memchr(ptr, 0, flen) != NULL)
        ISO_TRACE_RETURN_STATUS(IsoStatus_t, (ISO_ERR_INVALID_FORMAT));

    if (flen != 0u)
        memcpy(out, ptr, flen);
    ((uint8_t*)out)[flen] = 0;
    ISO_TRACE_RETURN_STATUS(IsoStatus_t, (ISO_OK));
}

/* Contract: Copy exact binary bytes using the caller-supplied input capacity. Return
 * copied length on success or zero on failure; do not append a terminator.
 */
IsoStatus_t getBin(uint16_t field, void* out, size_t* len) {
    ISO_TRACE_ENTER();
    SELF;
    DL_UINT8* ptr = NULL;
    DL_UINT16 flen = 0;
    IsoStatus_t status;
    if (!len)
        ISO_TRACE_RETURN_STATUS(IsoStatus_t, (ISO_ERR_INPUT));
    size_t capacity = *len;
    *len = 0;
    if (!out)
        ISO_TRACE_RETURN_STATUS(IsoStatus_t, (ISO_ERR_INPUT));

    status = fieldData(self, field, &ptr, &flen);
    if (status != ISO_OK)
        ISO_TRACE_RETURN_STATUS(IsoStatus_t, (status));
    if ((size_t)flen > capacity) {
        LOG_ERROR("expcted length = %lu, provided length = %lu",
                  (unsigned long)flen, (unsigned long)capacity);
        ISO_TRACE_RETURN_STATUS(IsoStatus_t, (ISO_ERR_BUFFER_TOO_SMALL));
    }

    if (flen != 0u)
        memcpy(out, ptr, flen);
    *len = flen;
    ISO_TRACE_RETURN_STATUS(IsoStatus_t, (ISO_OK));
}

#ifdef USE_DUMP

/* Contract: Legacy diagnostic formatter for the already decoded message. Its original
 * output policy remains unchanged; optional control-flow trace never attaches
 * field data.
 */
void dump(const DL_ISO8583_HANDLER* iHandler, const DL_ISO8583_MSG* iMsg) {
    ISO_TRACE_ENTER();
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
    ISO_TRACE_LEAVE();
}

/* Contract: Legacy frame diagnostic formatter. Separate from the optional control-flow
 * trace; the trace never receives frame bytes.
 */
void dumpRaw(const uint8_t* data, size_t len) {
    ISO_TRACE_ENTER();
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
    ISO_TRACE_LEAVE();
}

#endif

/* Contract: Add the established transport header to a complete ISO payload. Validate
 * destination capacity and length before advertising the new framed length;
 * overlapping source and destination are supported.
 */
static IsoStatus_t addHeader(uint8_t* buffer, size_t capacity,
                             const uint8_t* packedData, size_t* packedLen,
                             const IsoHeaderData_t* hd) {
    ISO_TRACE_ENTER();
    size_t payloadLen, declaredLen;
    uint16_t nii;

    if (!packedLen)
        ISO_TRACE_RETURN_STATUS(IsoStatus_t, (ISO_ERR_INPUT));
    payloadLen = *packedLen;
    *packedLen = 0;
    if (!buffer || !packedData || !hd)
        ISO_TRACE_RETURN_STATUS(IsoStatus_t, (ISO_ERR_INPUT));
    if (payloadLen == 0u ||
        payloadLen > (size_t)UINT16_MAX - ISO_TPDU_SIZE)
        ISO_TRACE_RETURN_STATUS(IsoStatus_t, (ISO_ERR_LENGTH_MISMATCH));
    /* Check space without overflowing size_t. No destination writes on
       validation failure. */
    if (capacity < ISO_FRAME_HEADER_SIZE ||
        payloadLen > capacity - ISO_FRAME_HEADER_SIZE)
        ISO_TRACE_RETURN_STATUS(IsoStatus_t, (ISO_ERR_BUFFER_TOO_SMALL));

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
    ISO_TRACE_RETURN_STATUS(IsoStatus_t, (ISO_OK));
}

/* ===== PACK ===== */

/* Contract: Serialize the current wrapper MTI and fields into a bounded payload. Set the
 * reported length to zero on error; callers must not send a partially written
 * buffer.
 */
IsoStatus_t pack(uint8_t* data, size_t capacity, size_t* outlen) {
    ISO_TRACE_ENTER();
    SELF;
    DL_UINT16 out_len = 0;
    if (!outlen)
        ISO_TRACE_RETURN_STATUS(IsoStatus_t, (ISO_ERR_INPUT));
    *outlen = 0;
    if (!data)
        ISO_TRACE_RETURN_STATUS(IsoStatus_t, (ISO_ERR_INPUT));
    if (capacity == 0u)
        ISO_TRACE_RETURN_STATUS(IsoStatus_t, (ISO_ERR_BUFFER_TOO_SMALL));
    if (!isValidMTI((const uint8_t*)self->mti, 4u))
        ISO_TRACE_RETURN_STATUS(IsoStatus_t, (ISO_ERR_PACK));

    if (DL_ISO8583_MSG_SetField_Bin(0, (const uint8_t*)self->mti,
                                   4u, &self->msg) != kDL_ERR_NONE)
        ISO_TRACE_RETURN_STATUS(IsoStatus_t, (ISO_ERR_PACK));

    if (DL_ISO8583_MSG_PackBounded(&self->handler, &self->msg, data,
                                   capacity, &out_len) != kDL_ERR_NONE)
        ISO_TRACE_RETURN_STATUS(IsoStatus_t, (ISO_ERR_PACK));

    *outlen = (size_t)out_len;

#ifdef USE_DUMP
    dump(&self->handler, &self->msg);
#endif
    ISO_TRACE_RETURN_STATUS(IsoStatus_t, (ISO_OK));
}

/* ===== COMPLETE FRAME ===== */

/* Contract: Pack directly after the transport header and finalize framing only after
 * successful packing. Avoid a duplicate payload allocation and report exact
 * complete frame length.
 */
static IsoStatus_t packFrame(uint8_t* buffer, size_t capacity,
                             size_t* outlen, const IsoHeaderData_t* hd) {
    ISO_TRACE_ENTER();
    size_t payloadCapacity, payloadLen = 0;
    IsoStatus_t status;

    if (!outlen)
        ISO_TRACE_RETURN_STATUS(IsoStatus_t, (ISO_ERR_INPUT));
    *outlen = 0;
    if (!buffer || !hd)
        ISO_TRACE_RETURN_STATUS(IsoStatus_t, (ISO_ERR_INPUT));
    if (capacity <= ISO_FRAME_HEADER_SIZE)
        ISO_TRACE_RETURN_STATUS(IsoStatus_t, (ISO_ERR_BUFFER_TOO_SMALL));

    payloadCapacity = capacity - ISO_FRAME_HEADER_SIZE;
    if (payloadCapacity > ISO_MAX_BUFFER)
        payloadCapacity = ISO_MAX_BUFFER;
    if (payloadCapacity > (size_t)UINT16_MAX - ISO_TPDU_SIZE)
        payloadCapacity = (size_t)UINT16_MAX - ISO_TPDU_SIZE;

    status = pack(buffer + ISO_FRAME_HEADER_SIZE, payloadCapacity,
                  &payloadLen);
    if (status != ISO_OK)
        ISO_TRACE_RETURN_STATUS(IsoStatus_t, (status));

    status = addHeader(buffer, capacity, buffer + ISO_FRAME_HEADER_SIZE,
                       &payloadLen, hd);
    if (status == ISO_OK)
        *outlen = payloadLen;
    ISO_TRACE_RETURN_STATUS(IsoStatus_t, (status));
}

/* ===== PARSE ===== */

/* Contract: Reset old message storage and accept exactly one bounded transport frame.
 * Validate framing and MTI before success; leave the wrapper empty on failure.
 * Does not authenticate the response.
 */
IsoStatus_t parse(const uint8_t* data, size_t len) {
    ISO_TRACE_ENTER();
    SELF;
    size_t declaredSize, payloadSize;
    DL_UINT8* ptr = NULL;
    DL_UINT16 fieldLen = 0;

    /* A failed receive must not leave the previous transaction visible. */
    reset();
    if (!data)
        ISO_TRACE_RETURN_STATUS(IsoStatus_t, (ISO_ERR_INPUT));
    if (len < ISO_FRAME_HEADER_SIZE)
        ISO_TRACE_RETURN_STATUS(IsoStatus_t, (ISO_ERR_LENGTH_MISMATCH));

#ifdef USE_DUMP
    dumpRaw(data, len);
#endif
    declaredSize = ((size_t)data[0] << 8u) | (size_t)data[1];
    if (declaredSize < ISO_TPDU_SIZE ||
        declaredSize != len - ISO_LENGTH_PREFIX_SIZE)
        ISO_TRACE_RETURN_STATUS(IsoStatus_t, (ISO_ERR_LENGTH_MISMATCH));

    payloadSize = declaredSize - ISO_TPDU_SIZE;
    if (payloadSize == 0u || payloadSize > DL_MAX_UINT16)
        ISO_TRACE_RETURN_STATUS(IsoStatus_t, (ISO_ERR_LENGTH_MISMATCH));

    ISO_TRACE_POINT("receive-payload-span-validated");
    /* The library consumes one complete message and rolls back on error.
       Decode in place without the legacy temporary receive buffer. */
    if (DL_ISO8583_MSG_Unpack(&self->handler, data + ISO_FRAME_HEADER_SIZE,
                              (DL_UINT16)payloadSize, &self->msg)
        != kDL_ERR_NONE) {
        reset();
        ISO_TRACE_RETURN_STATUS(IsoStatus_t, (ISO_ERR_PARSE));
    }

    ISO_TRACE_POINT("oscar-payload-decoded");
    if (DL_ISO8583_MSG_GetField_Bin(0, &self->msg, &ptr, &fieldLen)
            != kDL_ERR_NONE ||
        !isValidMTI(ptr, fieldLen)) {
        reset();
        ISO_TRACE_RETURN_STATUS(IsoStatus_t, (ISO_ERR_PARSE));
    }

    memcpy(self->mti, ptr, 4u);
    self->mti[4] = '\0';
    ISO_TRACE_POINT("receive-mti-validated");

#ifdef USE_DUMP
    dump(&self->handler, &self->msg);
#endif
    ISO_TRACE_RETURN_STATUS(IsoStatus_t, (ISO_OK));
}

/* Contract: Install the wrapper method table and initialize its static instance. Keep
 * the existing object layout and initialization policy.
 */
OOP_CTOR(Iso8583) {
    ISO_TRACE_ENTER();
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
    ISO_TRACE_LEAVE();
}

/* Contract: Return the borrowed singleton. The one-time constructor establishes its
 * permanent storage; callers never free it. The module is not reentrant or
 * independently thread-safe.
 */
Iso8583* iso8583(void) {
    ISO_TRACE_ENTER();
    CALL_ONCE(__iso8583 = &instance;
              OOP_CALL_CTOR(Iso8583, __iso8583););
    ISO_TRACE_RETURN(Iso8583*, (__iso8583));
}