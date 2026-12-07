// #include "shortcutMgr.h"

// #include "logger.h"

// /* Trace route, result, and lifecycle only. Never log key values or PIN data.
// */ typedef struct {
//     ShortcutAction action;
//     void*          actionData;
//     bool           active;
// } ShortcutPending;

// typedef struct {
//     const ShortcutDef* defs; /* Borrowed immutable array. */
//     size_t             count;
//     ShortcutPinConfig  pin;
//     bool               hasPinConfig;
//     bool               configured;
//     ShortcutPending    pending;
// } ShortcutSession;

// static ShortcutSession session;

// static bool isBusy(void) { return session.pending.active; }

// static bool configure(const ShortcutDef* defs, size_t count,
//                       const ShortcutPinConfig* pinConfig) {
//     size_t i;
//     size_t j;
//     bool   needsPin = false;

//     if (session.pending.active) {
//         LOG_TRACE("shortcutMgr.configure: rejected while PIN is pending");
//         return false;
//     }
//     if (!defs || count == 0U) {
//         LOG_TRACE("shortcutMgr.configure: rejected empty definitions");
//         return false;
//     }

//     for (i = 0U; i < count; ++i) {
//         if (defs[i].action && defs[i].requiresPin) {
//             needsPin = true;
//         }
//         for (j = i + 1U; j < count; ++j) {
//             if (defs[i].key == defs[j].key) {
//                 LOG_TRACE("shortcutMgr.configure: rejected duplicate key");
//                 return false;
//             }
//         }
//     }
//     if (needsPin && (!pinConfig || !pinConfig->verify)) {
//         LOG_TRACE("shortcutMgr.configure: rejected missing PIN verifier");
//         return false;
//     }

//     /* Rejecting a configuration must not alter the previous valid one. */
//     session.defs         = defs;
//     session.count        = count;
//     session.hasPinConfig = (pinConfig != NULL);
//     if (pinConfig) {
//         session.pin = *pinConfig;
//     } else {
//         ShortcutPinConfig empty = {0};
//         session.pin             = empty;
//     }
//     session.configured = true;
//     LOG_TRACE("shortcutMgr.configure: accepted; count=%lu protected=%d",
//               (unsigned long)count, (int)needsPin);
//     return true;
// }

// static void clearPending(void) {
//     session.pending.active     = false;
//     session.pending.action     = NULL;
//     session.pending.actionData = NULL;
// }

// /** Invoked by PinMgr when the protected shortcut completes. */
// static void pinDone(PinMgrResult result, const char* pin, uint16_t pinLen,
//                     void* userData) {
//     ShortcutAction     action;
//     ShortcutPinFailure failure;
//     void*              actionData;
//     void*              failureData;

//     (void)pin; /* runVerified never delivers plaintext to consumers. */
//     (void)pinLen;

//     if (userData != &session.pending || !session.pending.active) {
//         LOG_TRACE(
//             "shortcutMgr.pinDone: inactive or unexpected callback ignored");
//         return;
//     }

//     action      = session.pending.action;
//     actionData  = session.pending.actionData;
//     failure     = session.pin.onFailure;
//     failureData = session.pin.failureData;
//     clearPending(); /* Allow callbacks to re-enter/configure the manager. */

//     LOG_TRACE("shortcutMgr.pinDone: authentication result=%d", (int)result);
//     if (result == PIN_MGR_VALID) {
//         if (action) {
//             LOG_TRACE("shortcutMgr.pinDone: executing authenticated action");
//             action(actionData);
//         }
//     } else if (failure) {
//         LOG_TRACE("shortcutMgr.pinDone: calling failure handler");
//         failure(result, failureData);
//     } else {
//         LOG_TRACE("shortcutMgr.pinDone: no failure handler configured");
//     }
// }

// static ShortcutResult handle(Key_t key) {
//     size_t             i;
//     const ShortcutDef* def = NULL;
//     PinMgr*            pin;

//     if (!session.configured) {
//         LOG_TRACE("shortcutMgr.handle: rejected; no configuration");
//         return SHORTCUT_REJECTED;
//     }

//     if (session.pending.active) {
//         LOG_TRACE("shortcutMgr.handle: busy; PIN entry pending");
//         return SHORTCUT_BUSY;
//     }

//     for (i = 0U; i < session.count; ++i) {
//         if (session.defs[i].key == key) {
//             def = &session.defs[i];
//             break;
//         }
//     }
//     if (!def) {
//         return SHORTCUT_NOT_FOUND;
//     }
//     if (!def->action) {
//         return SHORTCUT_DISABLED;
//     }

//     if (!def->requiresPin) {
//         ShortcutAction action     = def->action;
//         void*          actionData = def->actionData;
//         LOG_TRACE("shortcutMgr.handle: executing unprotected action");
//         action(actionData);
//         return SHORTCUT_EXECUTED;
//     }

//     if (!session.hasPinConfig || !session.pin.verify) {
//         LOG_TRACE("shortcutMgr.handle: rejected; PIN policy unavailable");
//         return SHORTCUT_REJECTED;
//     }
//     pin = pinMgr();
//     if (!pin || !pin->runVerified) {
//         LOG_TRACE("shortcutMgr.handle: rejected; PinMgr unavailable");
//         return SHORTCUT_REJECTED;
//     }
//     if (pin->isActive && pin->isActive()) {
//         LOG_TRACE("shortcutMgr.handle: busy; PinMgr already active");
//         return SHORTCUT_BUSY;
//     }

//     /* Preserve the selected action, not the key or a UI State. */
//     session.pending.action     = def->action;
//     session.pending.actionData = def->actionData;
//     session.pending.active     = true;
//     LOG_TRACE("shortcutMgr.handle: starting authenticated shortcut");

//     if (!pin->runVerified(&session.pin.input, session.pin.verify,
//                           session.pin.verifyData, pinDone, &session.pending))
//                           {
//         /* Initial rejection normally emits no callback. A synchronous
//          * provider failure may have already called pinDone(). */
//         if (session.pending.active) {
//             clearPending();
//         }
//         LOG_TRACE("shortcutMgr.handle: PinMgr rejected initial request");
//         return SHORTCUT_REJECTED;
//     }
//     return SHORTCUT_PIN_REQUESTED;
// }

// ShortcutMgr* shortcutMgr(void) {
//     static ShortcutMgr manager = {
//         .configure = configure, .handle = handle, .isBusy = isBusy};
//     return &manager;
// }
