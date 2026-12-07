// #ifndef SHORTCUT_MGR_H_
// #define SHORTCUT_MGR_H_

// #include <stdbool.h>
// #include <stddef.h>

// #include "eventAll.h"      /* Key_t */
// #include "pinMgr/pinMgr.h" /* InputCfg, PinMgrResult, PinMgrVerify */

// /**
//  * ShortcutMgr never sees or stores a UI State.
//  * Actions receive their own application-owned context, if any.
//  * Invoke only on the UI/event-loop thread (not inside an ISR).
//  */
// typedef void (*ShortcutAction)(void* userData);

// /** Called on PIN failure (INVALID, CANCELED, TIMEOUT, ERROR, etc.). */
// typedef void (*ShortcutPinFailure)(PinMgrResult result, void* userData);

// /** Immutable shortcut definition; memory must outlive configuration. */
// typedef struct {
//     Key_t          key;
//     ShortcutAction action;     /* NULL = disabled/reserved */
//     void*          actionData; /* Borrowed until action is invoked */
//     bool           requiresPin;
// } ShortcutDef;

// /** PIN policy is copied at configure time; nested pointers are borrowed. */
// typedef struct {
//     InputCfg           input;
//     PinMgrVerify       verify;
//     void*              verifyData;
//     ShortcutPinFailure onFailure;
//     void*              failureData;
// } ShortcutPinConfig;

// typedef enum {
//     SHORTCUT_NOT_FOUND,
//     SHORTCUT_DISABLED,
//     SHORTCUT_EXECUTED,
//     SHORTCUT_PIN_REQUESTED,
//     SHORTCUT_BUSY,
//     SHORTCUT_REJECTED
// } ShortcutResult;

// typedef struct {
//     /** Install shortcut definitions and optional PIN policy. Reject
//     duplicate
//      * keys and configuration changes while a PIN request is pending. */
//     bool (*configure)(const ShortcutDef* defs, size_t count,
//                       const ShortcutPinConfig* pinConfig);

//     /** Dispatch a key with no State or other UI argument. */
//     ShortcutResult (*handle)(Key_t key);

//     /** True while waiting for the PIN completion callback. */
//     bool (*isBusy)(void);
// } ShortcutMgr;

// /** Static singleton; call from one UI/event-loop thread only. */
// ShortcutMgr* shortcutMgr(void);

// #endif /* SHORTCUT_MGR_H_ */
