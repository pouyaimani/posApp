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

/* Modified version: Steps 1, 2 and 4 - storage, bounded codec and lifecycle. */

#ifndef __INC_DL_ISO8583
#define __INC_DL_ISO8583

#include "dl_base.h"
#include "dl_err.h"
#include "dl_str.h"

#include "dl_iso8583_common.h"
#include "dl_iso8583_fields.h"

/******************************************************************************/

// Initializes a new or previously released message. To use static allocation,
// supply a dedicated nonoverlapping buffer valid for the message's lifetime.
// Validate wider capacities against DL_MAX_UINT16 before converting.
// For another transaction in the same storage mode, call Reset instead.
// Do not call Init on a live message without releasing it first.
void DL_ISO8583_MSG_Init(DL_UINT8* _iStaticBuf, DL_UINT16 _iStaticBufSize,
                         DL_ISO8583_MSG* ioMsg);

// Erases/releases all owned field data while preserving the original storage
// mode and static arena binding. May be called on an initialized empty message.
void DL_ISO8583_MSG_Reset(DL_ISO8583_MSG* ioMsg);

// Releases field data and detaches the static arena (never frees the caller's
// buffer). Call Init before using the message again.
void DL_ISO8583_MSG_Free(DL_ISO8583_MSG* ioMsg);

// Removes a field and erases its owned data. Clearing a missing field succeeds.
// Dynamic storage is freed; the static tail is reclaimed when possible.
DL_ERR DL_ISO8583_MSG_ClearField(DL_UINT16 iField, DL_ISO8583_MSG* ioMsg);

/******************************************************************************/

// allocates and sets the specified (string) field
// NB iField range is 0..kDL_ISO8583_MAX_FIELD_IDX
// returns: error code
DL_ERR DL_ISO8583_MSG_SetField_Str(DL_UINT16 iField, const DL_UINT8* iDataStr,
                                   DL_ISO8583_MSG* ioMsg);

// allocates and sets the specified field
// NB iField range is 0..kDL_ISO8583_MAX_FIELD_IDX
// NB iDataLen is a true 16-bit data length. Validate any wider source
// length against DL_MAX_UINT16 before converting to DL_UINT16.
// NB iData can be NULL if iDataLen is 0
// NB both modes support field replacement. Same/shorter fields and the static
// tail can be reused in place. Larger non-tail fields may need new storage.
// On allocation failure the old value is preserved. Source storage may alias
// existing field data but must contain the full requested readable span.
// returns: error code
DL_ERR DL_ISO8583_MSG_SetField_Bin(DL_UINT16 iField, const DL_UINT8* _iData,
                                   DL_UINT16 _iDataLen, DL_ISO8583_MSG* ioMsg);

/******************************************************************************/

// NB iField range is 0..kDL_ISO8583_MAX_FIELD_IDX
// returns: 1 if the field is set / 0 otherwise
int DL_ISO8583_MSG_HaveField(DL_UINT16 iField, const DL_ISO8583_MSG* iMsg);

/******************************************************************************/

// NB iField range is 0..kDL_ISO8583_MAX_FIELD_IDX
// outputs: oPtr - borrowed pointer, valid until the field/message is changed
// returns: error code
DL_ERR DL_ISO8583_MSG_GetField_Str(DL_UINT16 iField, const DL_ISO8583_MSG* iMsg,
                                   DL_UINT8** oPtr);

// NB iField range is 0..kDL_ISO8583_MAX_FIELD_IDX
// outputs: oPtr     - borrowed pointer, valid until field/message is changed
//			oByteLen - byte length of field data
// returns: error code
DL_ERR DL_ISO8583_MSG_GetField_Bin(DL_UINT16 iField, const DL_ISO8583_MSG* iMsg,
                                   DL_UINT8** oPtr, DL_UINT16* oByteLen);

/******************************************************************************/

// Preferred packing API. iByteArrCapacity is the actual writable capacity.
// Returns an error and sets *oNumBytes to 0 on failure; output may be partial.
// Input fields and the destination buffer must not overlap.
DL_ERR DL_ISO8583_MSG_PackBounded(const DL_ISO8583_HANDLER* iHandler,
                                 const DL_ISO8583_MSG* iMsg,
                                 DL_UINT8* ioByteArr,
                                 size_t iByteArrCapacity,
                                 DL_UINT16* oNumBytes);

// Legacy compatibility only. Cannot check actual output buffer capacity.
// Migrate all callers to DL_ISO8583_MSG_PackBounded().
DL_ERR DL_ISO8583_MSG_Pack(const DL_ISO8583_HANDLER* iHandler,
                           const DL_ISO8583_MSG* iMsg, DL_UINT8* ioByteArr,
                           DL_UINT16* oNumBytes);

// iByteArrSize is a true 16-bit length. Validate wider lengths before conversion.
// ioMsg must be initialized and empty; an existing populated message is
// rejected without modification. Input must contain exactly one complete
// message and must not overlap message storage.
// On decode failure partial results are erased/released and the storage mode
// is retained; the static allocation cursor is rewound to the arena start.
DL_ERR DL_ISO8583_MSG_Unpack(const DL_ISO8583_HANDLER* iHandler,
                             const DL_UINT8* iByteArr, DL_UINT16 iByteArrSize,
                             DL_ISO8583_MSG* ioMsg);

/******************************************************************************/

// outputs the contents of the ISO8583 message to the specified file
// inputs : iOutFile - output stream
//          _iEolStr - EOL terminator string, defaults to '\n' if NULL
//          iHandler - ISO8583 handler instance
//          iMsg     - ISO8583 message
// returns: none
void DL_ISO8583_MSG_Dump(FILE* iOutFile, const char* _iEolStr,
                         const DL_ISO8583_HANDLER* iHandler,
                         const DL_ISO8583_MSG*     iMsg);

/******************************************************************************/

#endif /* __INC_DL_ISO8583 */
