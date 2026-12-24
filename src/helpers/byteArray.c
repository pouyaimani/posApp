/* Application trace revision (diagnostics only): Owned heap ByteArray lifetime. Stack and borrowed arrays use different
 * lifetime rules.
 * Control-flow logs use the existing ISO8583 logger category.
 */
#include "byteArray.h"
#include "error.h"
#include "sys/sys.h"
#include "logger.h"

/* Contract: Initialize fresh heap-owned ByteArray storage. Reject a zero or
 * unrepresentable capacity; allocation failure leaves an empty descriptor.
 * Never call on a live heap or stack-owned descriptor.
 */
int8_t byteArrayInit(ByteArray* ba, size_t size) {
    LOG_ISO("%s: enter", __func__);
    if (!ba) {
        LOG_ISO("%s: return status = %d", __func__, (int)ERR_NULL_PARAMETER);
        return ERR_NULL_PARAMETER;
    }

    /* The caller supplies a fresh or previously destroyed object. */
    ba->data = NULL;
    ba->len = 0u;
    ba->capacity = 0u;

    if (size == 0u || (size_t)(uint32_t)size != size) {
        LOG_ISO("%s: return status = %d", __func__, (int)ERR_NOK);
        return ERR_NOK;
    }

    ba->data = MEM_ALLOC(size);
    if (!ba->data) {
        LOG_ISO("%s: return status = %d", __func__, (int)ERR_NOK);
        return ERR_NOK;
    }

    memset(ba->data, 0, size);
    ba->capacity = (uint32_t)size;
    LOG_DEBUG("ByteArray: data memory is created.");
    LOG_ISO("%s: return status = %d", __func__, (int)ERR_OK);
    return ERR_OK;
}

/* Contract: Release heap-owned data and clear its descriptor. An empty descriptor is
 * safe to destroy; never free stack-backed or borrowed storage here.
 */
int8_t byteArrayDestroy(ByteArray* ba) {
    LOG_ISO("%s: enter", __func__);
    if (!ba) {
        LOG_ISO("%s: return status = %d", __func__, (int)ERR_NULL_PARAMETER);
        return ERR_NULL_PARAMETER;
    }

    if (ba->data) {
        MEM_FREE(ba->data);
        LOG_DEBUG("ByteArray: data memory is destroyed.");
    }
    ba->data = NULL;
    ba->len = 0u;
    ba->capacity = 0u;
    LOG_ISO("%s: return status = %d", __func__, (int)ERR_OK);
    return ERR_OK;
}