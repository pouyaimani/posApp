/******************************************************************************/
/*                                                                            */
/* Copyright (C) 2001-2007 Oscar Sanderson                                    */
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
/* Base Types / Constants                                                     */
/*                                                                            */
/******************************************************************************/

/* Modified version: Step 5 - portable fixed-width types and integer helpers. */

#ifndef __INC_DL_BASE
#define __INC_DL_BASE

#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <assert.h>
#include <stdint.h>
#include <limits.h>

#if CHAR_BIT != 8
#error OSCAR ISO8583 requires 8-bit bytes
#endif

/******************************************************************************/
//
// OPERATING SYSTEM / ENVIRONMENT SETTINGS
//

// DL_WIN32	(Target = Windows 32)
// DL_UNIX	(Target = UNIX)

#if defined(WIN32) || defined(_WIN32)
/* Win32 */
#define DL_WIN32
#else
/* Unix (assumed) */
#define DL_UNIX
#endif

#if 0
#ifdef DL_WIN32
/* Include Windows header file */
#include <windows.h>
#endif /* DL_WIN32 */
#endif

// Debug
#ifdef DEBUG
#define DL_DEBUG
#endif

/******************************************************************************/
//
// TYPES
//

/* Exact widths are protocol properties, not OS properties. */
typedef uint8_t  DL_UINT8;
typedef int8_t   DL_SINT8;
typedef uint16_t DL_UINT16;
typedef int16_t  DL_SINT16;
typedef uint32_t DL_UINT32;
typedef int32_t  DL_SINT32;

// NB not used by all library code!
typedef DL_UINT8  DL_CHAR;
typedef DL_UINT32 DL_UCHAR; // unicode character

/******************************************************************************/
//
// CONSTANTS (INTEGER TYPES)
//

#define DL_SIZE_OF_UINT8  3 /* 0..255    */
#define DL_SIZE_OF_SINT8  4 /* -128..127 */
#define DL_SIZE_OF_UINT16 5 /* 0-65535   */
#define DL_SIZE_OF_SINT16 6

#define DL_SIZE_OF_UINT24 8

#define DL_SIZE_OF_UINT32 10
#define DL_SIZE_OF_SINT32 11

#define DL_MAX_UINT8  UINT8_MAX
#define DL_MAX_UINT16 UINT16_MAX
#define DL_MAX_UINT24 UINT32_C(0x00ffffff)
#define DL_MAX_UINT32 UINT32_MAX

/******************************************************************************/
//
// CONSTANTS (ASCII CHARACTERS)
//

#define kDL_ASCII_NULL 0x00
#define kDL_ASCII_HT   0x09
#define kDL_ASCII_LF   0x0A
#define kDL_ASCII_CR   0x0D
#define kDL_ASCII_SP   0x20

#define kDL_ASCII_QUOTE        0x22
#define kDL_ASCII_APOSTROPHE   0x27
#define kDL_ASCII_FORWARDSLASH 0x2F
#define kDL_ASCII_BACKSLASH    0x5C

/******************************************************************************/
//
// MACROS (BIT MANIPULATION)
//

/* Bit indices are zero-based. Invalid indices produce a zero mask so
   the operations do not perform an out-of-range shift. SET/CLEAR require
   a writable 32-bit unsigned integer lvalue. */
static inline DL_UINT32 DL_BitMask(uintmax_t bit) {
    return bit < 32u ? (DL_UINT32)(UINT32_C(1) << bit) : UINT32_C(0);
}

#define DL_BIT_TEST(value, bit) \
    (((DL_UINT32)(value) & DL_BitMask((uintmax_t)(bit))) != 0u)

#define DL_BIT_SET(value, bit) \
    ((value) |= DL_BitMask((uintmax_t)(bit)))

#define DL_BIT_CLEAR(value, bit) \
    ((value) &= (DL_UINT32)~DL_BitMask((uintmax_t)(bit)))

/******************************************************************************/
//
// BYTE-ARR -> INTEGER (big-endian wire order)
//

/* Use byte reads instead of aligned integer loads. The buffer must contain
   the corresponding number of readable bytes. Each argument is evaluated
   once; the conversion does not advance the caller's pointer. */
static inline DL_UINT16 DL_BytesToUint16(const void* bytes) {
    const unsigned char* p = (const unsigned char*)bytes;
    return (DL_UINT16)(((DL_UINT32)p[0] << 8) | (DL_UINT32)p[1]);
}

static inline DL_UINT32 DL_BytesToUint24(const void* bytes) {
    const unsigned char* p = (const unsigned char*)bytes;
    return ((DL_UINT32)p[0] << 16) |
           ((DL_UINT32)p[1] << 8) | (DL_UINT32)p[2];
}

static inline DL_UINT32 DL_BytesToUint32(const void* bytes) {
    const unsigned char* p = (const unsigned char*)bytes;
    return ((DL_UINT32)p[0] << 24) | ((DL_UINT32)p[1] << 16) |
           ((DL_UINT32)p[2] << 8) | (DL_UINT32)p[3];
}

#define DL_BYTES_TO_UINT16(byteArr) DL_BytesToUint16((byteArr))
#define DL_BYTES_TO_UINT24(byteArr) DL_BytesToUint24((byteArr))
#define DL_BYTES_TO_UINT32(byteArr) DL_BytesToUint32((byteArr))

/******************************************************************************/
//
// INTEGER -> BYTE-ARR (big-endian wire order)
//

/* The buffer must contain the corresponding number of writable bytes.
   Values wider than the selected wire representation retain the low bits,
   as in the original helpers. These functions do not advance the pointer. */
static inline void DL_Uint16ToBytes(DL_UINT16 value, void* bytes) {
    unsigned char* p = (unsigned char*)bytes;
    p[0] = (unsigned char)((DL_UINT32)value >> 8);
    p[1] = (unsigned char)value;
}

static inline void DL_Uint24ToBytes(DL_UINT32 value, void* bytes) {
    unsigned char* p = (unsigned char*)bytes;
    p[0] = (unsigned char)(value >> 16);
    p[1] = (unsigned char)(value >> 8);
    p[2] = (unsigned char)value;
}

static inline void DL_Uint32ToBytes(DL_UINT32 value, void* bytes) {
    unsigned char* p = (unsigned char*)bytes;
    p[0] = (unsigned char)(value >> 24);
    p[1] = (unsigned char)(value >> 16);
    p[2] = (unsigned char)(value >> 8);
    p[3] = (unsigned char)value;
}

#define DL_UINT16_TO_BYTES(iVal, oArr) DL_Uint16ToBytes((DL_UINT16)(iVal), (oArr))
#define DL_UINT24_TO_BYTES(iVal, oArr) DL_Uint24ToBytes((DL_UINT32)(iVal), (oArr))
#define DL_UINT32_TO_BYTES(iVal, oArr) DL_Uint32ToBytes((DL_UINT32)(iVal), (oArr))

/******************************************************************************/
//
// MACROS (ASCII-HEX <--> NIBBLE)
//

#define DL_ASCHEX_2_NIBBLE(aschex)                                             \
    (((aschex) >= 'a') ? (((aschex) - 'a') % 6) + 10                           \
                       : (((aschex) >= 'A') ? (((aschex) - 'A') % 6) + 10      \
                                            : ((aschex) - '0') % 10))

#define DL_NIBBLE_2_ASCHEX(nibble)                                             \
    (((nibble) > 9) ? (((nibble) - 10) % 6) + 'A' : ((nibble) + '0'))

/******************************************************************************/
//
// MACROS (INTEGER COMPARISON)
//

#define MIN(x, y) ((x) < (y) ? (x) : (y))

#define MAX(x, y) ((x) > (y) ? (x) : (y))

/******************************************************************************/
//
// MACROS (INTEGER ADDITION)
//

/* Saturating addition: validate available headroom before adding. */
static inline DL_UINT32 DL_Uint32AddWithLimit(DL_UINT32 initial,
                                             DL_UINT32 addition,
                                             DL_UINT32 limit) {
    if (initial >= limit || addition > limit - initial)
        return limit;
    return initial + addition;
}

#define DL_UINT32_AddWithLimit(initial, addition, limit) \
    DL_Uint32AddWithLimit((DL_UINT32)(initial), (DL_UINT32)(addition), (DL_UINT32)(limit))

/******************************************************************************/

#endif /* __INC_DL_BASE */
