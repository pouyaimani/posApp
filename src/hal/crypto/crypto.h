#ifndef CRYPTO_H_
#define CRYPTO_H_

#include <stdint.h>
#include <stddef.h>
#include "error.h"

#define CRYPTO_SHA1_LEN   20u
#define CRYPTO_SHA256_LEN 32u

Error_t cryptoSha1(const uint8_t* data, size_t len, uint8_t* hash);

#endif