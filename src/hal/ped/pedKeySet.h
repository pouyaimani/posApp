#ifndef PED_KEY_SET_H_
#define PED_KEY_SET_H_

#include <stdbool.h>
#include <stdint.h>
#include "error.h"

typedef enum {
    PED_KEYSET_UNAVAILABLE = 0,
    PED_KEYSET_READY,
    PED_KEYSET_UPDATING
} PedKeySetState;

Error_t pedKeySetGetState(PedKeySetState* state);

bool pedKeySetIsReady(void);

Error_t pedKeySetBeginUpdate(void);

Error_t pedKeySetCompleteUpdate(void);

#endif