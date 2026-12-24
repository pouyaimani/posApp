#ifndef ISO_BUILD_FORMAT_H_
#define ISO_BUILD_FORMAT_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Zero-padded unsigned decimal, exactly width digits plus NUL.
   Reject overflow instead of silently narrowing or truncating. */
static inline bool isoFormatFixedDecimal(uint64_t value, char* out,
                                          size_t capacity, size_t width) {
    if (!out || capacity == 0u)
        return false;
    out[0] = 0;
    if (width == 0u || width >= capacity)
        return false;

    out[width] = 0;
    for (size_t i = width; i > 0u; --i) {
        out[i - 1u] = (char)('0' + value % 10u);
        value /= 10u;
    }
    if (value != 0u) {
        out[0] = 0;
        return false;
    }
    return true;
}

#endif
