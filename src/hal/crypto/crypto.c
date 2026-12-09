#include "crypto.h"
#include "logger.h"

#ifdef DEVICE_TRENDITT3RTOS
#include "t3Rtos/crypto_t3Rtos.h"
#endif

Error_t cryptoSha1(const uint8_t* data, size_t len, uint8_t* hash) {

    if (!data || !hash)
        return ERR_NULL_PARAMETER;

    if (len == 0u)
        return ERR_BAD_PARAMETER;

#ifdef DEVICE_TRENDITT3RTOS

    return cryptoT3RtosSha1(data, len, hash);

#else

    return ERR_NOT_SUPPORTED;

#endif
}