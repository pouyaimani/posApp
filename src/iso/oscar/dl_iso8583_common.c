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

/* Modified version: Steps 1 and 4 - field allocation and reusable storage. */

#include "dl_iso8583_common.h"

/******************************************************************************/

DL_ERR _DL_ISO8583_MSG_AllocField(DL_UINT16 iField, DL_UINT16 iSize,
                                  DL_ISO8583_MSG* ioMsg, DL_UINT8** oPtr) {
    DL_ERR err;
    DL_UINT8* tmpPtr;
    void* allocated = NULL;
    DL_UINT32 allocSize;

    if (oPtr == NULL)
        return kDL_ERR_OTHER;

    *oPtr = NULL;
    if (ioMsg == NULL || iField > kDL_ISO8583_MAX_FIELD_IDX)
        return kDL_ERR_OTHER;

    /* This internal helper allocates only an absent field. The public
       setter owns the replacement/rollback and erasure policy. */
    if (ioMsg->field[iField].ptr != NULL)
        return kDL_ERR_OTHER;

    /* Reserve one extra byte for the field's terminating NUL. */
    allocSize = (DL_UINT32)iSize + 1u;

    if (ioMsg->sPtrStart != NULL) {
        size_t remaining;

        remaining = (size_t)(ioMsg->sPtrEnd - ioMsg->sPtrNext);
        if (allocSize > remaining)
            return kDL_ERR_OTHER;

        tmpPtr = ioMsg->sPtrNext;
        ioMsg->sPtrNext += (size_t)allocSize;
    } else {
        /* Use a real void* output variable for DL_MEM_malloc. */
        err = DL_MEM_malloc(allocSize, &allocated);
        if (err)
            return err;

        tmpPtr = (DL_UINT8*)allocated;
    }

    ioMsg->field[iField].len = iSize;
    ioMsg->field[iField].ptr = tmpPtr;
    *oPtr = tmpPtr;
    return kDL_ERR_NONE;
}

/******************************************************************************/

void DL_ISO8583_COMMON_SetHandler(DL_ISO8583_DEF_CONST DL_ISO8583_FIELD_DEF* iFieldDefArr,
                                  DL_UINT8              iFieldDefItems,
                                  DL_ISO8583_HANDLER*   oData) {
    /* init outputs */
    DL_MEM_memset((void*)oData, 0, sizeof(DL_ISO8583_HANDLER));

    /* set fields */
    oData->fieldArr   = iFieldDefArr;
    oData->fieldItems = iFieldDefItems;

    return;
}

/******************************************************************************/
