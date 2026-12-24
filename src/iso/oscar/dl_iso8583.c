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
/* dl_iso8583.c - An implementation of the ISO-8583 message protocol          */
/*                                                                            */
/******************************************************************************/

/* Modified version: Steps 1, 2, 4 and 5 - storage, bounded codec and portable
 * types. */

#include "dl_iso8583.h"
#include "logger.h"

/******************************************************************************/

/* Erase bytes owned by this message before releasing/reusing them.
   Volatile stores prevent the compiler from eliminating the wipe. */
static void MessageErase(DL_UINT8* ptr, size_t count) {
    volatile DL_UINT8* p = ptr;

    while (count != 0) {
        *p++ = 0;
        --count;
    }
}

void DL_ISO8583_MSG_Init(DL_UINT8* _iStaticBuf, DL_UINT16 _iStaticBufSize,
                         DL_ISO8583_MSG* ioMsg) {
    if (ioMsg == NULL)
        return;

    /* init structure */
    DL_MEM_memset((void*)ioMsg, 0, sizeof(DL_ISO8583_MSG));

    /* set mode to 'static' if required */
    if (_iStaticBuf) {
        ioMsg->sPtrStart = _iStaticBuf;
        ioMsg->sPtrNext  = _iStaticBuf;
        ioMsg->sPtrEnd   = _iStaticBuf + _iStaticBufSize;
    }

    return;
}

/******************************************************************************/

/* Release owned storage once; Reset and Free each clear metadata once. */
static void ReleaseOwnedStorage(DL_ISO8583_MSG* ioMsg) {
    DL_UINT16 i;

    if (ioMsg->sPtrStart != NULL) {
        /* Erase the entire used arena span, including non-tail holes. */
        MessageErase(ioMsg->sPtrStart,
                     (size_t)(ioMsg->sPtrNext - ioMsg->sPtrStart));
        ioMsg->sPtrNext = ioMsg->sPtrStart;
    } else {
        for (i = 0; i <= kDL_ISO8583_MAX_FIELD_IDX; ++i) {
            DL_ISO8583_MSG_FIELD* field = &ioMsg->field[i];
            if (field->ptr != NULL) {
                MessageErase(field->ptr, (size_t)field->len + 1u);
                DL_MEM_free(field->ptr);
            }
        }
    }
}

/* Clear all fields while retaining the caller-selected storage mode. */
void DL_ISO8583_MSG_Reset(DL_ISO8583_MSG* ioMsg) {
    if (ioMsg == NULL)
        return;

    ReleaseOwnedStorage(ioMsg);
    DL_MEM_memset(ioMsg->field, 0, sizeof(ioMsg->field));
}

/* Release owned fields and detach any caller-owned static arena. */
void DL_ISO8583_MSG_Free(DL_ISO8583_MSG* ioMsg) {
    if (ioMsg == NULL)
        return;

    ReleaseOwnedStorage(ioMsg);
    DL_MEM_memset(ioMsg, 0, sizeof(*ioMsg));
}

/******************************************************************************/

/* An allocation can be reclaimed without moving any other borrowed pointers
   when it is the last live span in the bump arena. */
static int IsStaticTail(const DL_ISO8583_MSG*       msg,
                        const DL_ISO8583_MSG_FIELD* field) {
    return msg->sPtrStart != NULL && field->ptr != NULL &&
           field->ptr + (size_t)field->len + 1u == msg->sPtrNext;
}

DL_ERR DL_ISO8583_MSG_ClearField(DL_UINT16 iField, DL_ISO8583_MSG* ioMsg) {
    DL_ISO8583_MSG_FIELD* field;

    if (ioMsg == NULL || iField > kDL_ISO8583_MAX_FIELD_IDX)
        return kDL_ERR_OTHER;

    field = &ioMsg->field[iField];

    if (field->ptr != NULL) {
        int tail = IsStaticTail(ioMsg, field);
        MessageErase(field->ptr, (size_t)field->len + 1u);

        if (ioMsg->sPtrStart != NULL) {
            if (tail)
                ioMsg->sPtrNext = field->ptr;
            field->ptr = NULL;
        } else {
            DL_MEM_free(field->ptr);
        }
    }

    /* An absent field is already cleared; success is idempotent. */
    field->len = 0;
    return kDL_ERR_NONE;
}

/******************************************************************************/

// allocates and sets the specified (string) field
// NB iField range is 0..kDL_ISO8583_MAX_FIELD_IDX
// returns: error code
DL_ERR DL_ISO8583_MSG_SetField_Str(DL_UINT16 iField, const DL_UINT8* iDataStr,
                                   DL_ISO8583_MSG* ioMsg) {
    size_t len;

    if (ioMsg == NULL || iDataStr == NULL || iField > kDL_ISO8583_MAX_FIELD_IDX)
        return kDL_ERR_OTHER;

    len = strlen((const char*)iDataStr);
    if (len > DL_MAX_UINT16)
        return kDL_ERR_OTHER;

    return DL_ISO8583_MSG_SetField_Bin(iField, iDataStr, (DL_UINT16)len, ioMsg);
}

/******************************************************************************/

// allocates and sets the specified field
// NB iField range is 0..kDL_ISO8583_MAX_FIELD_IDX
// NB iDataLen indicates the length of the data (0..n)
// NB iData can be NULL if iDataLen is 0
// returns: error code
DL_ERR DL_ISO8583_MSG_SetField_Bin(DL_UINT16 iField, const DL_UINT8* _iData,
                                   DL_UINT16 _iDataLen, DL_ISO8583_MSG* ioMsg) {
    DL_ERR               err;
    DL_UINT8*            ptr = NULL;
    DL_ISO8583_MSG_FIELD previous;
    int                  tail;
    int                  inPlace;

    if (ioMsg == NULL || iField > kDL_ISO8583_MAX_FIELD_IDX ||
        (_iDataLen != 0 && _iData == NULL))
        return kDL_ERR_OTHER;

    previous = ioMsg->field[iField];
    tail     = IsStaticTail(ioMsg, &previous);
    inPlace  = previous.ptr != NULL && _iDataLen <= previous.len;

    if (tail) {
        DL_UINT32 needed    = (DL_UINT32)_iDataLen + 1u;
        size_t    available = (size_t)(ioMsg->sPtrEnd - previous.ptr);

        /* The last static allocation may grow/shrink in place. */
        if (needed > available)
            return kDL_ERR_OTHER;
        inPlace = 1;
    }

    if (inPlace) {
        /* Same or shorter fields reuse storage. memmove supports aliasing
           with either the old data or other valid source storage. */
        if (_iDataLen != 0)
            memmove(previous.ptr, _iData, (size_t)_iDataLen);
        previous.ptr[_iDataLen] = kDL_ASCII_NULL;

        if (_iDataLen < previous.len) {
            MessageErase(previous.ptr + (size_t)_iDataLen + 1u,
                         (size_t)(previous.len - _iDataLen));
        }

        ioMsg->field[iField].len = _iDataLen;

        if (tail)
            ioMsg->sPtrNext = previous.ptr + (size_t)_iDataLen + 1u;

        return kDL_ERR_NONE;
    }

    /* For a new field or a larger non-tail allocation, keep the old bytes
       alive until successful allocation and copy. A failed allocation must
       leave the previous field and the arena cursor unchanged. */
    ioMsg->field[iField].ptr = NULL;
    err = _DL_ISO8583_MSG_AllocField(iField, _iDataLen, ioMsg, &ptr);
    if (err) {
        ioMsg->field[iField] = previous;
        return err;
    }

    if (_iDataLen != 0)
        memmove(ptr, _iData, (size_t)_iDataLen);
    ptr[_iDataLen] = kDL_ASCII_NULL;

    if (previous.ptr != NULL) {
        MessageErase(previous.ptr, (size_t)previous.len + 1u);
        if (ioMsg->sPtrStart == NULL)
            DL_MEM_free(previous.ptr);
    }

    return kDL_ERR_NONE;
}

/******************************************************************************/

// NB iField range is 0..kDL_ISO8583_MAX_FIELD_IDX
// returns: 1 if the field is set / 0 otherwise
int DL_ISO8583_MSG_HaveField(DL_UINT16 iField, const DL_ISO8583_MSG* iMsg) {
    if ((NULL != iMsg) && (iField <= kDL_ISO8583_MAX_FIELD_IDX) &&
        (NULL != iMsg->field[iField].ptr)) {
        return 1;
    }

    return 0;
}

/******************************************************************************/

// NB iField range is 0..kDL_ISO8583_MAX_FIELD_IDX
// outputs: oPtr - static pointer to field data
// returns: error code
DL_ERR DL_ISO8583_MSG_GetField_Str(DL_UINT16 iField, const DL_ISO8583_MSG* iMsg,
                                   DL_UINT8** oPtr) {
    DL_ERR err = kDL_ERR_OTHER; /* assume error */

    if (oPtr == NULL)
        return kDL_ERR_OTHER;

    /* init outputs */
    *oPtr = NULL;

    if ((NULL != iMsg) && (iField <= kDL_ISO8583_MAX_FIELD_IDX) &&
        (NULL != iMsg->field[iField].ptr)) {
        err   = kDL_ERR_NONE;
        *oPtr = iMsg->field[iField].ptr;
    }

    return err;
}

/******************************************************************************/

// NB iField range is 0..kDL_ISO8583_MAX_FIELD_IDX
// outputs: oPtr     - static pointer to field data
//			oByteLen - byte length of field data
// returns: error code
DL_ERR DL_ISO8583_MSG_GetField_Bin(DL_UINT16 iField, const DL_ISO8583_MSG* iMsg,
                                   DL_UINT8** oPtr, DL_UINT16* oByteLen) {
    DL_ERR err = kDL_ERR_OTHER; /* assume error */

    /* Initialize any valid outputs, even if the other is NULL. */
    if (oPtr != NULL)
        *oPtr = NULL;
    if (oByteLen != NULL)
        *oByteLen = 0;
    if (oPtr == NULL || oByteLen == NULL)
        return kDL_ERR_OTHER;

    if ((NULL != iMsg) && (iField <= kDL_ISO8583_MAX_FIELD_IDX) &&
        (NULL != iMsg->field[iField].ptr)) {
        err       = kDL_ERR_NONE;
        *oPtr     = iMsg->field[iField].ptr;
        *oByteLen = iMsg->field[iField].len;
    }

    return err;
}

/******************************************************************************/

/* This library's message format is MTI, primary bitmap, optional secondary
   bitmap, followed by the fields selected by the bitmap. */
static int MessageHandlerValid(const DL_ISO8583_HANDLER* handler) {
    DL_UINT16 i;

    if (handler == NULL || handler->fieldArr == NULL ||
        handler->fieldItems < 2 ||
        handler->fieldItems > kDL_ISO8583_MAX_FIELD_IDX + 1)
        return 0;

    if (DL_ISO8583_IS_BITMAP(handler->fieldArr[0].fieldType) ||
        !DL_ISO8583_IS_BITMAP(handler->fieldArr[1].fieldType))
        return 0;

    for (i = 2; i < handler->fieldItems; ++i) {
        if (DL_ISO8583_IS_BITMAP(handler->fieldArr[i].fieldType))
            return 0;
    }
    return 1;
}

DL_ERR DL_ISO8583_MSG_PackBounded(const DL_ISO8583_HANDLER* iHandler,
                                  const DL_ISO8583_MSG*     iMsg,
                                  DL_UINT8* ioByteArr, size_t iByteArrCapacity,
                                  DL_UINT16* oNumBytes) {
    DL_UINT8* curPtr = ioByteArr;
    DL_UINT16 fieldIdx;
    DL_ERR    err;
    size_t    limit, remaining;

    if (oNumBytes == NULL)
        return kDL_ERR_OTHER;
    *oNumBytes = 0;

    if (!MessageHandlerValid(iHandler) || iMsg == NULL || ioByteArr == NULL ||
        iMsg->field[0].ptr == NULL)
        return kDL_ERR_OTHER;

    /* The length output remains the legacy nominal 16-bit value. */
    limit     = (iByteArrCapacity > DL_MAX_UINT16) ? (size_t)DL_MAX_UINT16
                                                   : iByteArrCapacity;
    remaining = limit;

    /* Do not generate a bitmap for fields the handler cannot encode. */
    for (fieldIdx = iHandler->fieldItems; fieldIdx <= kDL_ISO8583_MAX_FIELD_IDX;
         ++fieldIdx) {
        if (iMsg->field[fieldIdx].ptr != NULL)
            return kDL_ERR_OTHER;
    }

    for (fieldIdx = 0; fieldIdx < iHandler->fieldItems; ++fieldIdx) {
        if (iMsg->field[fieldIdx].ptr != NULL || fieldIdx == 1) {
            err = _DL_ISO8583_FIELD_Pack(fieldIdx, iMsg, iHandler, &curPtr,
                                         &remaining);
            if (err) {
                LOG_ISO("ISO8583: field = %u, pack error = %lu",
                        (unsigned int)fieldIdx, (unsigned long)err);
                return err;
            }
        }
    }

    *oNumBytes = (DL_UINT16)(limit - remaining);
    return kDL_ERR_NONE;
}

/* Source-compatible legacy API. There is no capacity argument here, so
   safe usage requires the caller to guarantee sufficient output storage. */
DL_ERR DL_ISO8583_MSG_Pack(const DL_ISO8583_HANDLER* iHandler,
                           const DL_ISO8583_MSG* iMsg, DL_UINT8* ioByteArr,
                           DL_UINT16* oNumBytes) {
    return DL_ISO8583_MSG_PackBounded(iHandler, iMsg, ioByteArr,
                                      (size_t)DL_MAX_UINT16, oNumBytes);
}

/******************************************************************************/

DL_ERR DL_ISO8583_MSG_Unpack(const DL_ISO8583_HANDLER* iHandler,
                             const DL_UINT8* iByteArr, DL_UINT16 iByteArrSize,
                             DL_ISO8583_MSG* ioMsg) {
    const DL_UINT8* curPtr    = iByteArr;
    size_t          remaining = (size_t)iByteArrSize;
    DL_UINT16       fieldIdx;
    DL_ERR          err = kDL_ERR_NONE;

    if (!MessageHandlerValid(iHandler) || ioMsg == NULL || iByteArr == NULL ||
        (DL_UINT16)remaining != iByteArrSize)
        return kDL_ERR_OTHER;

    /* Decoding requires a fresh initialized message, not one with old fields.
       Reject a nonempty destination without modifying it. */
    for (fieldIdx = 0; fieldIdx <= kDL_ISO8583_MAX_FIELD_IDX; ++fieldIdx) {
        if (ioMsg->field[fieldIdx].ptr != NULL ||
            ioMsg->field[fieldIdx].len != 0)
            return kDL_ERR_OTHER;
    }

    if (ioMsg->sPtrStart != NULL && ioMsg->sPtrNext != ioMsg->sPtrStart)
        DL_ISO8583_MSG_Reset(ioMsg);

    /* Decode the MTI and bitmap, then decode every indicated field through
       the last configured field, even when remaining is zero. */
    for (fieldIdx = 0; fieldIdx < iHandler->fieldItems; ++fieldIdx) {
        if (fieldIdx < 2 || ioMsg->field[fieldIdx].len != 0) {
            err = _DL_ISO8583_FIELD_Unpack(fieldIdx, ioMsg, iHandler, &curPtr,
                                           &remaining);
            if (err) {
                LOG_ISO("ISO8583: field = %u, unpack error = %lu",
                        (unsigned int)fieldIdx, (unsigned long)err);
                break;
            }
        }
    }

    /* A bitmap must not select fields outside the handler's table. */
    if (!err) {
        for (fieldIdx = iHandler->fieldItems;
             fieldIdx <= kDL_ISO8583_MAX_FIELD_IDX; ++fieldIdx) {
            if (ioMsg->field[fieldIdx].len != 0) {
                err = kDL_ERR_OTHER;
                break;
            }
        }
    }

    /* Reject messages containing unexpected trailing bytes. */
    // if (!err && remaining != 0) {
    //     LOG_ISO("ISO8583: unpack failed. Unexpected trailing bytes = %lu",
    //             (unsigned long)remaining);

    //     err = kDL_ERR_OTHER;
    // }
    if (err) {
        /* Discard and erase partial fields while retaining the arena. */
        DL_ISO8583_MSG_Reset(ioMsg);
    }

    return err;
}

/******************************************************************************/

void DL_ISO8583_MSG_Dump(FILE* iOutFile, const char* _iEolStr,
                         const DL_ISO8583_HANDLER* iHandler,
                         const DL_ISO8583_MSG*     iMsg) {
    DL_UINT16   i;
    const char* tmpEOL = _iEolStr == NULL ? "\n" : _iEolStr;

    fprintf(iOutFile, "%s--------------- ISO8583 MSG DUMP ---------------%s",
            tmpEOL, tmpEOL);

    /* for each field */
    for (i = 0; i < (iHandler->fieldItems); i++) {
        if (NULL != iMsg->field[i].ptr) /* present */
        {
            fprintf(iOutFile, "[%03d] ", (int)i);
            fprintf(iOutFile, "%s%s", iMsg->field[i].ptr, tmpEOL);
        }

    } /* end-for(i) */

    fprintf(iOutFile, "------------------------------------------------%s%s",
            tmpEOL, tmpEOL);

    return;
}

/******************************************************************************/
