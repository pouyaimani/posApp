#ifndef RKI_TXN_CTX_H_
#define RKI_TXN_CTX_H_

#include <stddef.h>
#include <stdint.h>

#include "error.h"

#define RKI_OTP_MIN_LEN      1u
#define RKI_OTP_MAX_LEN      16u
#define RKI_HASH_LEN         20u
#define RKI_KEY_LEN          16u
#define RKI_MASTER_TOKEN_LEN 8u
#define RKI_PUBLIC_MAX_LEN   128u

typedef enum {
    RKI_STATE_IDLE = 0,
    RKI_STATE_STARTED,
    RKI_STATE_OTP_HASHED,
    RKI_STATE_PREPARED,
    RKI_STATE_MASTER_RESPONSE_RECEIVED,
    RKI_STATE_KEYS_DERIVED,
    RKI_STATE_MASTER_CONFIRMED,
    RKI_STATE_WORKING_KEYS_RECEIVED,
    RKI_STATE_COMPLETED,
    RKI_STATE_ECC_READY
} RkiState;

typedef struct {
    uint8_t data[RKI_PUBLIC_MAX_LEN + 1u];
    size_t  len;
} RkiPublicKey;

typedef struct {
    uint8_t mac[RKI_KEY_LEN];
    uint8_t pin[RKI_KEY_LEN];
    uint8_t data[RKI_KEY_LEN];
} RkiWrappedWorkingKeys;

typedef struct {
    RkiState state;

    /* OTP authentication. */
    uint8_t otpHash[RKI_HASH_LEN];

    /* ECC public keys. */
    RkiPublicKey posPublic;
    RkiPublicKey macPublic;
    RkiPublicKey masterPublic;

    /* Master key confirmation. */
    uint8_t encryptedMasterToken[RKI_MASTER_TOKEN_LEN];
    uint8_t masterTokenHash[RKI_HASH_LEN];

    /* Terminal information received during RKI1. */
    char terminalId[16];
    char merchantId[32];
    char acquirerIin[12];

    /* Encrypted working keys received during RKI3. */
    RkiWrappedWorkingKeys wrappedKeys;

    void* pspContext;

} RkiTxnContext;

typedef Error_t (*RkiSha1Fn)(const uint8_t* data, size_t len, uint8_t* hash);

Error_t rkiTxnAcceptOtp(RkiTxnContext* ctx, const char* otp, size_t otpLen,
                        RkiSha1Fn sha1);

void rkiTxnInit(RkiTxnContext* context);
void rkiTxnClear(RkiTxnContext* context);

#endif