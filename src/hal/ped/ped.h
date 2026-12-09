#ifndef PED_H_
#define PED_H_

#include "oop.h"
#include <stdbool.h>
#include "eventAll.h"
#include "error.h"

#define PIN_MAX_LEN            4
#define PIN_MIN_LEN            4
#define PED_PIN_ENTRY_TIME_OUT SECS(10)

typedef enum { PED_CRYPT_ENCRYPT = 0, PED_CRYPT_DECRYPT } PedCryptMode_t;

#define PED_TDES_BLOCK_LEN 8u
#define PED_RKI_KEY_LEN    16u
#define PED_KCV_LEN        4u

typedef enum PedKeyType_t {
    PED_KEY_MASTER,
    PED_KEY_PIN,
    PED_KEY_DATA,
    PED_KEY_MAC
} PedKeyType_t;

typedef enum PedKeyEv_t {
    PED_KEY_EV_DIGIT = 0,
    PED_KEY_EV_ENTER,
    PED_KEY_EV_CANCEL,
    PED_KEY_EV_CLEAR,
    PED_KEY_EV_NONE
} PedKeyEv_t;

typedef enum {
    PED_KEY_ROLE_MASTER = 0,
    PED_KEY_ROLE_PIN,
    PED_KEY_ROLE_DATA,
    PED_KEY_ROLE_MAC,

    /* RKI authentication keys */
    PED_KEY_ROLE_RKI_SHARED_MAC,
    PED_KEY_ROLE_RKI_NMPK,
    PED_KEY_ROLE_RKI_STAGED_NMPK,

    /* RKI master keys */
    PED_KEY_ROLE_RKI_MASTER,
    PED_KEY_ROLE_RKI_STAGED_MASTER,

    /* Temporary RKI data keys */
    PED_KEY_ROLE_RKI_TMP,
    PED_KEY_ROLE_RKI_TMH

} PedKeyRole_t;

typedef enum { PED_MAC_ALG_X99 = 0, PED_MAC_ALG_X919 } PedMacAlg_t;

#define PED_MAC_LEN 8U

OOP_DECLARE_CLASS(Ped)

OOP_VTABLE(Ped) {
    OOP_IMETHOD(void, Ped, init);
    OOP_IMETHOD(PedErr_t, Ped, injectKey, PedKeyType_t, uint8_t*, size_t);
    OOP_IMETHOD(PedErr_t, Ped, enterPinEntryMode);
    OOP_IMETHOD(PedErr_t, Ped, exitPinEntryMode);
    OOP_IMETHOD(PedErr_t, Ped, getPinBlock, char* pan, char* out, size_t len);
    OOP_IMETHOD(PedErr_t, Ped, getMac, size_t keyLen, uint8_t* in, size_t inLen,
                uint8_t* out);
    OOP_IMETHOD(PedErr_t, Ped, encryptAccountData, void* buffer, int bufLen,
                void* decryptedData);
    OOP_IMETHOD(PedErr_t, Ped, getKcv, PedKeyType_t, char*, size_t);
    OOP_IMETHOD(PedKeyEv_t, Ped, poll);
    OOP_IMETHOD(PedErr_t, Ped, getMacForKey, PedKeyRole_t role,
                PedMacAlg_t algorithm, const uint8_t* in, size_t inLen,
                uint8_t* out, size_t outSize);
    OOP_IMETHOD(PedErr_t, Ped, injectPlainKey, PedKeyRole_t destination,
                const uint8_t* key, size_t keyLen);

    OOP_IMETHOD(PedErr_t, Ped, injectWrappedKey, PedKeyRole_t source,
                PedKeyRole_t destination, const uint8_t* key, size_t keyLen,
                const uint8_t* kcv, size_t kcvLen);

    OOP_IMETHOD(PedErr_t, Ped, cryptDataForKey, PedKeyRole_t role,
                PedCryptMode_t mode, uint8_t* in, size_t inLen, uint8_t* out,
                size_t outSize);
};

OOP_CLASS(Ped) {
    OOP_IMPLEMENTS(Ped);
    OOP_METHOD(PedErr_t, enterPinEntryMode);
    OOP_METHOD(PedErr_t, exitPinEntryMode);
    OOP_METHOD(PedErr_t, injectMasterKey, uint8_t*, size_t);
    OOP_METHOD(PedErr_t, injectDataKey, uint8_t*, size_t);
    OOP_METHOD(PedErr_t, injectPinKey, uint8_t*, size_t);
    OOP_METHOD(PedErr_t, injectMacKey, uint8_t*, size_t);
    OOP_METHOD(PedErr_t, getMac, size_t keyLen, uint8_t* in, size_t inLen,
               uint8_t* out);
};

OOP_CTOR(Ped);

Ped* ped(void);

#define PED_INIT() OOP_CALL(ped(), init)

#endif