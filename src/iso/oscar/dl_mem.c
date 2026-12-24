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

/* Modified version: Step 1 - allocation and field-storage safety. */

#include "dl_mem.h"
#include "sys/sys.h"

/******************************************************************************/

// allocates a chunk of memory
// returns: error code
DL_ERR DL_MEM_malloc(DL_UINT32 iNumBytes, void** oPtr) {
    size_t numBytes = (size_t)iNumBytes;

    if (oPtr == NULL)
        return kDL_ERR_OTHER;

    *oPtr = NULL;
    if ((DL_UINT32)numBytes != iNumBytes)
        return kDL_ERR_MEM_ALLOC;

    return DL_MEM_callocWithInit(1, numBytes, oPtr);
}

/* Based on calloc. Zero items or zero item size return success / NULL.
   Otherwise initializes the allocated bytes to zero on success.
   Returns: error code (0 on success). */
DL_ERR DL_MEM_callocWithInit(DL_UINT32 numItems, size_t itemSize, void** out) {
    size_t numBytes;

    if (out == NULL)
        return kDL_ERR_OTHER;

    *out = NULL;

    if (numItems == 0 || itemSize == 0)
        return kDL_ERR_NONE;

    /* Check before multiplying, using the allocator's size type. */
    if (numItems > (size_t)-1 / itemSize)
        return kDL_ERR_MEM_ALLOC;

    numBytes = (size_t)numItems * itemSize;
    *out = MEM_ALLOC(numBytes);
    if (*out == NULL)
        return kDL_ERR_MEM_ALLOC;

    DL_MEM_memset(*out, 0, numBytes);
    return kDL_ERR_NONE;
}

/******************************************************************************/
