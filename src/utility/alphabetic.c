#include "alphabetic.h"
#include "sys/sys.h" /* GET_TICK(): millisecond tick count */
#include <string.h>

/* Preserve the existing General-mode mapping exactly. */
static const char* const generalMap[10] = {
    ",*#0",    "QZqz.1",  "ABCabc2",   "DEFdef3", "GHIghi4",
    "JKLjkl5", "MNOmno6", "PQRSpqrs7", "TUVtuv8", "WXYZwxyz9"};

static const char* const uppercaseMap[10] = {
    " ", "QZ", "ABC", "DEF", "GHI", "JKL", "MNO", "PQRS", "TUV", "WXYZ"};

static const char* const lowercaseMap[10] = {
    " ", "qz", "abc", "def", "ghi", "jkl", "mno", "pqrs", "tuv", "wxyz"};

/* Key_t need not have contiguous or numeric enum values. */
static int keyToDigit(Key_t key) {
    switch (key) {
    case KEY_0:
        return 0;
    case KEY_1:
        return 1;
    case KEY_2:
        return 2;
    case KEY_3:
        return 3;
    case KEY_4:
        return 4;
    case KEY_5:
        return 5;
    case KEY_6:
        return 6;
    case KEY_7:
        return 7;
    case KEY_8:
        return 8;
    case KEY_9:
        return 9;
    default:
        return -1;
    }
}

static void endTap(AlphebaticContext* ctx) {
    ctx->tapActive  = false;
    ctx->tapIndex   = 0;
    ctx->lastKey    = KEY_NONE;
    ctx->lastLength = 0;
    ctx->lastChar   = '\0';
    ctx->lastTickMs = 0;
}

/* Returns capacity if str has no NUL terminator within its capacity. */
static size_t boundedLength(const char* str, size_t capacity) {
    size_t len = 0;
    while (len < capacity && str[len] != '\0')
        ++len;
    return len;
}

void alphebaticInit(AlphebaticContext* ctx, uint32_t timeoutMs) {
    if (ctx == NULL)
        return;
    ctx->timeoutMs = timeoutMs;
    alphebaticReset(ctx);
}

void alphebaticReset(AlphebaticContext* ctx) {
    if (ctx == NULL)
        return;
    ctx->mode = ALPHABETIC_MODE_GENERAL;
    endTap(ctx);
}

void alphebaticCommit(AlphebaticContext* ctx) {
    if (ctx != NULL)
        endTap(ctx);
}

void alphebaticSetMode(AlphebaticContext* ctx, AlphabeticMode mode) {
    if (ctx == NULL || mode < ALPHABETIC_MODE_GENERAL ||
        mode >= ALPHABETIC_MODE_COUNT)
        return;
    ctx->mode = mode;
    endTap(ctx);
}

AlphabeticMode alphebaticGetMode(const AlphebaticContext* ctx) {
    return ctx != NULL ? ctx->mode : ALPHABETIC_MODE_GENERAL;
}

AlphabeticEvent alphebaticAddKey(AlphebaticContext* ctx, char* str,
                                 size_t capacity, Key_t key) {
    if (ctx == NULL || key == KEY_NONE)
        return ALPHABETIC_EVENT_NONE;

    if (key == KEY_FUNCTION) {
        ctx->mode = ctx->mode >= ALPHABETIC_MODE_LOWERCASE
                        ? ALPHABETIC_MODE_GENERAL
                        : (AlphabeticMode)(ctx->mode + 1);
        endTap(ctx);
        return ALPHABETIC_EVENT_MODE_CHANGED;
    }

    if (str == NULL || capacity == 0)
        return ALPHABETIC_EVENT_NONE;

    const size_t len = boundedLength(str, capacity);
    if (len == capacity) /* Not NUL-terminated within supplied bounds. */
        return ALPHABETIC_EVENT_NONE;

    if (key == KEY_CLEAR) {
        if (len != 0)
            str[len - 1] = '\0';
        endTap(ctx);
        return len != 0 ? ALPHABETIC_EVENT_TEXT_CHANGED : ALPHABETIC_EVENT_NONE;
    }

    const int digit = keyToDigit(key);
    if (digit < 0)
        return ALPHABETIC_EVENT_NONE;

    const char* map;
    if (ctx->mode == ALPHABETIC_MODE_NUMBERS) {
        /* Every numeric key press appends, even consecutive identical ones. */
        if (len >= capacity - 1) {
            endTap(ctx);
            return ALPHABETIC_EVENT_NONE;
        }
        str[len]     = (char)('0' + digit);
        str[len + 1] = '\0';
        endTap(ctx);
        return ALPHABETIC_EVENT_TEXT_CHANGED;
    }

    switch (ctx->mode) {
    case ALPHABETIC_MODE_GENERAL:
        map = generalMap[digit];
        break;
    case ALPHABETIC_MODE_UPPERCASE:
        map = uppercaseMap[digit];
        break;
    case ALPHABETIC_MODE_LOWERCASE:
        map = lowercaseMap[digit];
        break;
    default:
        return ALPHABETIC_EVENT_NONE;
    }

    const size_t mapLen = strlen(map);
    if (mapLen == 0)
        return ALPHABETIC_EVENT_NONE;

    /* Single-character mappings (notably space) should append each time. */
    if (mapLen == 1) {
        if (len >= capacity - 1) {
            endTap(ctx);
            return ALPHABETIC_EVENT_NONE;
        }
        str[len]     = map[0];
        str[len + 1] = '\0';
        endTap(ctx);
        return ALPHABETIC_EVENT_TEXT_CHANGED;
    }

    const uint32_t now  = GET_TICK();
    const bool canCycle = ctx->tapActive && ctx->lastKey == key &&
                          len == ctx->lastLength && len > 0 &&
                          str[len - 1] == ctx->lastChar &&
                          (uint32_t)(now - ctx->lastTickMs) <= ctx->timeoutMs;

    if (canCycle) {
        ctx->tapIndex = (uint8_t)((ctx->tapIndex + 1u) % mapLen);
        str[len - 1]  = map[ctx->tapIndex];
    } else {
        if (len >= capacity - 1) {
            endTap(ctx);
            return ALPHABETIC_EVENT_NONE;
        }
        ctx->tapIndex = 0;
        str[len]      = map[0];
        str[len + 1]  = '\0';
    }

    ctx->tapActive  = true;
    ctx->lastKey    = key;
    ctx->lastTickMs = now;
    ctx->lastLength = canCycle ? len : len + 1;
    ctx->lastChar   = map[ctx->tapIndex];
    return ALPHABETIC_EVENT_TEXT_CHANGED;
}
