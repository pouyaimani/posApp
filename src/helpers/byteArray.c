/* Application trace revision (diagnostics only): Owned heap ByteArray lifetime. Stack and borrowed arrays use different
 * lifetime rules.
 * Define ISO8583_TRACE_ENABLED=1 for metadata-only control-flow tracing.
 */
#include "byteArray.h"
#include "isoTrace.h"
#include "error.h"
#include "sys/sys.h"
#include "logger.h"

/* Contract: Initialize fresh heap-owned ByteArray storage. Reject a zero or
 * unrepresentable capacity; allocation failure leaves an empty descriptor.
 * Never call on a live heap or stack-owned descriptor.
 */
int8_t byteArrayInit(ByteArray* ba, size_t size) {
    ISO_TRACE_ENTER();
    if (!ba)
        ISO_TRACE_RETURN_STATUS(int8_t, (ERR_NULL_PARAMETER));

    /* The caller supplies a fresh or previously destroyed object. */
    ba->data = NULL;
    ba->len = 0u;
    ba->capacity = 0u;

    if (size == 0u || (size_t)(uint32_t)size != size)
        ISO_TRACE_RETURN_STATUS(int8_t, (ERR_NOK));

    ba->data = MEM_ALLOC(size);
    if (!ba->data)
        ISO_TRACE_RETURN_STATUS(int8_t, (ERR_NOK));

    memset(ba->data, 0, size);
    ba->capacity = (uint32_t)size;
    LOG_DEBUG("ByteArray: data memory is created.");
    ISO_TRACE_RETURN_STATUS(int8_t, (ERR_OK));
}

/* Contract: Release heap-owned data and clear its descriptor. An empty descriptor is
 * safe to destroy; never free stack-backed or borrowed storage here.
 */
int8_t byteArrayDestroy(ByteArray* ba) {
    ISO_TRACE_ENTER();
    if (!ba)
        ISO_TRACE_RETURN_STATUS(int8_t, (ERR_NULL_PARAMETER));

    if (ba->data) {
        MEM_FREE(ba->data);
        LOG_DEBUG("ByteArray: data memory is destroyed.");
    }
    ba->data = NULL;
    ba->len = 0u;
    ba->capacity = 0u;
    ISO_TRACE_RETURN_STATUS(int8_t, (ERR_OK));
}