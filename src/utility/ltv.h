#ifndef LTV_H_
#define LTV_H_

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

typedef struct {
    int  len;       /* Decimal wire length: tag byte + value bytes. */
    char tag[4];    /* Two decimal characters, NUL terminated. */
    char data[256]; /* ASCII hex value, NUL terminated. */
} LtvStructInfo;

/* Output capacity includes the terminating NUL.
 * Returns false and clears the output string on failure.
 * Input strings must be valid NUL-terminated strings.
 */
bool setCommonLtv(const char* deviceSerial, const char* version, int iLang,
                  char* buff, size_t capacity);
bool setTopupLtv(const char* deviceSerial, const char* version, int iLang,
                 const char* code, const char* phone, char* buff,
                 size_t capacity);
bool setVoucherLtv(const char* deviceSerial, const char* version, int iLang,
                   const char* code, char* buff, size_t capacity);
bool setBillLtv(const char* deviceSerial, const char* version, int iLang,
                const char* billId, const char* paymentId, char* buff,
                size_t capacity);

/* len excludes any C string terminator.
 * Returns tag count or -1 on error. Do not use output on error.
 * Pass NULL, 0 for tags/capacity to validate and count only.
 * Exact end or trailing complete "00" pairs are accepted.
 * Source and destination must not overlap.
 */
int unpackLtv(const char* buffer, size_t len, LtvStructInfo* tags,
              size_t capacity);

#endif
