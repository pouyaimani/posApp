#include "crypto_t3Rtos.h"
#include "sdkGlobal.h"

#define HASHTYPE_1   0
#define HASHTYPE_256 1

Error_t cryptoT3RtosSha1(const uint8_t* data, size_t len, uint8_t* hash) {
    ddi_arith_hash(data, len, hash, HASHTYPE_1);

    return ERR_OK;
}