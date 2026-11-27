#ifndef KEYPAD_EVENT_H
#define KEYPAD_EVENT_H

#include "event.h"

typedef enum Key_t {
    KEY_NONE = -1,
    KEY_0    = 0,
    KEY_1    = 1,
    KEY_2    = 2,
    KEY_3    = 3,
    KEY_4    = 4,
    KEY_5    = 5,
    KEY_6    = 6,
    KEY_7    = 7,
    KEY_8    = 8,
    KEY_9    = 9,
    KEY_ENTER,
    KEY_ESC,
    KEY_UP,
    KEY_DOWN,
    KEY_CLEAR,
    KEY_ALPHA,
    KEY_FUNCTION,
    KEY_POWER_LONG
} Key_t;

typedef enum { KEY_STATE_PRESSED = 0, KEY_STATE_RELEASED } KeyState_t;

typedef struct {
    Key_t key;
    void (*handle)(void* arg);
} KeyHandler;

const KeyHandler* findKeyHandler(KeyHandler* handler, size_t size, Key_t key);

OOP_CLASS(KeypadEvent) {
    OOP_EXTENDS(Event);

    Key_t      key;
    KeyState_t state;
    char       keyStr;
};

/* ctor */
OOP_CTOR(KeypadEvent);

void keypadEventRegister(void);

#endif