#include "keypad.h"

#include "core/stateMachine/event.h"
#include "core/eventloop/eventloop.h"
#include "logger.h"
#include "error.h"

Keypad* __keypad;

#ifdef DEVICE_TRENDITT3RTOS
#include "t3Rtos/keypad_t3Rtos.h"

static void constructT3Rtos() {
    static KeypadT3Rtos obj;
    __keypad = (Keypad*)&obj;
    OOP_CALL_CTOR(Keypad, __keypad);
    OOP_CALL_CTOR(KeypadT3Rtos, &obj);
}

#endif

static Key_t getKey(Keypad* self) {
    Key_t pressedKey = self->key;
    self->key        = KEY_NONE;
    return pressedKey;
}

static bool isPressed(Keypad* self) { return self->key != KEY_NONE; }

/* Last key observed during polling. */
static Key_t s_previousKey = KEY_NONE;

/**
 * @brief Convert a numeric key to its ASCII character.
 *
 * @param key Key identifier.
 * @return ASCII digit, or '\0' for non-numeric keys.
 */
static char keyToChar(Key_t key) {
    if (key >= KEY_0 && key <= KEY_9) {
        return (char)('0' + (key - KEY_0));
    }

    return '\0';
}

/**
 * @brief Create and dispatch a keypad event.
 *
 * @param key   Key identifier.
 * @param state Key press/release state.
 */
static void dispatchKeyEvent(Key_t key, KeyState_t state) {
    if (key == KEY_NONE) {
        return;
    }

    KeypadEvent* ev = (KeypadEvent*)createEvent(SM_EVENT_KEYPAD);
    RETURN_IF_NULL(ev, ;);

    ev->key    = key;
    ev->state  = state;
    ev->keyStr = keyToChar(key);

    LOG_TRACE("Keypad event: key=%d state=%s", (int)key,
              state == KEY_STATE_PRESSED ? "PRESSED" : "RELEASED");

    DISPATCH_EVENT(ev);
}

/**
 * @brief Poll keypad and dispatch state transition events.
 *
 * The device driver must report:
 * - KEY_NONE when no key is physically pressed.
 * - The currently held key on every poll while pressed.
 *
 * Duplicate states do not generate events.
 */
static void ioRead(void) {
    if (__keypad == NULL) {
        return;
    }

    OOP_CALL(__keypad, readKey);

    /*
     * KEY_NONE means there is no pending keypad event.
     * It does NOT indicate a physical release.
     */
    if (__keypad->key == KEY_NONE) {
        return;
    }

    Key_t      key   = __keypad->key;
    KeyState_t state = __keypad->keyState;

    if (__keypad->beep) {
        __keypad->beep();
    }

    /* Consume the pending event. */
    __keypad->key = KEY_NONE;

    dispatchKeyEvent(key, state);
}

static void registerIo(void) {
    s_previousKey = KEY_NONE;
    getEventloop()->registerChecker(ioRead);
}

static void unregisterIo(void) {
    getEventloop()->unregisterChecker(ioRead);
    s_previousKey = KEY_NONE;
}

static void setBeepCb(BeepCb beepCb) { __keypad->beep = beepCb; }

OOP_CTOR(Keypad) {
    LOG_TRACE("Constructing keypad ...");
    self->key              = KEY_NONE;
    self->keyState         = KEY_STATE_RELEASED;
    self->registerIo       = registerIo;
    self->unregisterIo     = unregisterIo;
    self->vtable.getKey    = getKey;
    self->vtable.isPressed = isPressed;
    self->setBeepCb        = setBeepCb;
    keypadEventRegister();
    registerIo();
}

Keypad* keypad() {
    CALL_ONCE(
#ifdef DEVICE_TRENDITT3RTOS
        constructT3Rtos();
#else
#error Deivce keypad is undefined. Make sure correct device is chosen and its keypad driver is developed.
#endif
    );
    return __keypad;
}