#ifndef ALPHABETIC_H
#define ALPHABETIC_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "eventAll.h"

/* Keep your existing project include that defines Key_t here. */

typedef enum {
    ALPHABETIC_MODE_GENERAL = 0,
    ALPHABETIC_MODE_NUMBERS,
    ALPHABETIC_MODE_UPPERCASE,
    ALPHABETIC_MODE_LOWERCASE,
    ALPHABETIC_MODE_COUNT
} AlphabeticMode;

typedef enum {
    ALPHABETIC_EVENT_NONE = 0,
    ALPHABETIC_EVENT_TEXT_CHANGED,
    ALPHABETIC_EVENT_MODE_CHANGED
} AlphabeticEvent;

/* One instance per independent input field; no dynamic allocation. */
typedef struct {
    uint32_t       timeoutMs;
    uint32_t       lastTickMs;
    size_t         lastLength;
    Key_t          lastKey;
    uint8_t        tapIndex;
    char           lastChar;
    AlphabeticMode mode;
    bool           tapActive;
} AlphebaticContext;

void alphebaticInit(AlphebaticContext* ctx, uint32_t timeoutMs);
void alphebaticReset(AlphebaticContext* ctx);
/* End the current multi-tap sequence without changing the mode. */
void            alphebaticCommit(AlphebaticContext* ctx);
void            alphebaticSetMode(AlphebaticContext* ctx, AlphabeticMode mode);
AlphabeticMode  alphebaticGetMode(const AlphebaticContext* ctx);
AlphabeticEvent alphebaticAddKey(AlphebaticContext* ctx, char* str,
                                 size_t capacity, Key_t key);

#endif /* ALPHABETIC_H */
