#ifndef LTV_H_
#define LTV_H_

#include <stddef.h>

typedef struct {
    int  len;       /* Tag plus value, in bytes before hex encoding. */
    char tag[4];
    char data[256]; /* Hex text without the tag. Both strings are terminated. */
} LtvStructInfo;

typedef enum {
    LTV_OK = 0,
    LTV_ERR_INVALID_PARAM,
    LTV_ERR_INVALID_LENGTH,
    LTV_ERR_INVALID_HEX,
    LTV_ERR_TRUNCATED,
    LTV_ERR_BUFFER_TOO_SMALL,
    LTV_ERR_TOO_MANY_ITEMS
} LtvError_t;

/* Use separate input, output and result storage. Input strings are
 * NUL-terminated, at most 98 bytes each. outSize includes space for NUL.
 * encodedLen excludes NUL. On error it is zero and out is unchanged. */
LtvError_t setCommonLtv(const char* serial, const char* version, int lang,
                        char* out, size_t outSize, size_t* encodedLen);
LtvError_t setVoucherLtv(const char* serial, const char* version, int lang,
                         const char* code, char* out, size_t outSize,
                         size_t* encodedLen);
LtvError_t setTopupLtv(const char* serial, const char* version, int lang,
                       const char* code, const char* phone,
                       char* out, size_t outSize, size_t* encodedLen);
LtvError_t setBillLtv(const char* serial, const char* version, int lang,
                      const char* billId, const char* paymentId,
                      char* out, size_t outSize, size_t* encodedLen);

/* bufferLen excludes any C terminator. A final ASCII "00" is optional.
 * itemCapacity counts structures. On failure itemCount is zero and
 * the caller must discard any entries already written. */
LtvError_t unpackLtv(const char* buffer, size_t bufferLen, LtvStructInfo* items,
                     size_t itemCapacity, size_t* itemCount);

#endif
