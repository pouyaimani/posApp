#ifndef ISO_BUILD_FORMAT_H_
#define ISO_BUILD_FORMAT_H_

/* Application trace revision (diagnostics only): Small bounded decimal formatter used by multiple request setters and MTIs.
 * Define ISO8583_TRACE_ENABLED=1 for metadata-only control-flow tracing.
 */
#include <stdbool.h>
#include "isoTrace.h"
#include <stddef.h>
#include <stdint.h>

/* Zero-padded unsigned decimal, exactly width digits plus NUL.
   Reject overflow instead of silently narrowing or truncating. */
/* Contract: Format exactly width unsigned decimal digits plus NUL. Reject insufficient
 * capacity or a number that cannot fit instead of truncating; clear a usable
 * output on failure.
 */
static inline bool isoFormatFixedDecimal(uint64_t value, char* out,
                                          size_t capacity, size_t width) {
    ISO_TRACE_ENTER();
    if (!out || capacity == 0u)
        ISO_TRACE_RETURN_BOOL(bool, (false));
    out[0] = 0;
    if (width == 0u || width >= capacity)
        ISO_TRACE_RETURN_BOOL(bool, (false));

    out[width] = 0;
    for (size_t i = width; i > 0u; --i) {
        out[i - 1u] = (char)('0' + value % 10u);
        value /= 10u;
    }
    if (value != 0u) {
        out[0] = 0;
        ISO_TRACE_RETURN_BOOL(bool, (false));
    }
    ISO_TRACE_RETURN_BOOL(bool, (true));
}

#endif
