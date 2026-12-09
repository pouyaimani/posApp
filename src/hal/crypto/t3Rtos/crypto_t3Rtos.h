#ifndef CRYPTO_T3RTOS_H_
#define CRYPTO_T3RTOS_H_

#include "../crypto.h"

Error_t cryptoT3RtosSha1(const uint8_t* data, size_t len, uint8_t* hash);

#endif