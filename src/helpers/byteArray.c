#include "byteArray.h"
#include "error.h"
#include "sys/sys.h"
#include "logger.h"

int8_t byteArrayInit(ByteArray* ba, size_t size) {
    if (!ba)
        return ERR_NULL_PARAMETER;

    /* The caller supplies a fresh or previously destroyed object. */
    ba->data = NULL;
    ba->len = 0u;
    ba->capacity = 0u;

    if (size == 0u || (size_t)(uint32_t)size != size)
        return ERR_NOK;

    ba->data = MEM_ALLOC(size);
    if (!ba->data)
        return ERR_NOK;

    memset(ba->data, 0, size);
    ba->capacity = (uint32_t)size;
    LOG_DEBUG("ByteArray: data memory is created.");
    return ERR_OK;
}

int8_t byteArrayDestroy(ByteArray* ba) {
    if (!ba)
        return ERR_NULL_PARAMETER;

    if (ba->data) {
        MEM_FREE(ba->data);
        LOG_DEBUG("ByteArray: data memory is destroyed.");
    }
    ba->data = NULL;
    ba->len = 0u;
    ba->capacity = 0u;
    return ERR_OK;
}