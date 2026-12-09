#include "inputMgr.h"

#include <stdbool.h>
#include <stddef.h>
#include <string.h>

#include "logger.h"
#include "mylvgl.h"
#include "display.h"
#include "ui/inbox.h"
#include "ui/button.h"
#include "utility/utility.h"
#include "phrases/phrases.h"
#include "font/myFont.h"
#include "sys/sys.h"
#include "error.h"
#include "statusBar/statusBar.h"

/*
 * Diagnostic policy:
 *   - Log lifecycle, configuration, state and result codes.
 *   - Never log input/input formatting contents, output contents, keypad key
 *     values or PED payloads: these may contain a PIN or other secrets.
 *   - Logging does not intentionally change the existing lifecycle policy.
 */

static InputMgr manager; /**< Singleton public interface and current request. */
static bool initialized; /**< True after state, controllers, and UI exist. */
static bool active;      /**< Request accepted and not yet completed/exited. */
static bool entered; /**< Input state is current; prevents same-state reruns. */
static bool
    providerStarted; /**< Provider start succeeded and needs one stop. */

static InputBox  inputBox;   /**< Widget displaying formatted input. */
static Button    confirmBut; /**< Existing visual confirmation affordance. */
static Button    cancelBut;  /**< Existing visual cancellation affordance. */
static lv_obj_t* title;      /**< Request title label. */
static lv_obj_t* info;       /**< Request help/instruction label. */

InputFinishCtx
    inFinishCtx; /**< Optional shared application callback context. */

/** Return the controller for a supported input source. */
static InputController* controllerFor(InputType type) {
    LOG_INPMGR("inputMgr.controllerFor: lookup type=%d", (int)type);

    switch (type) {
    case INPUT_TYPE_KEYPAD:
        LOG_INPMGR("inputMgr.controllerFor: selected keypad controller");
        return &keypadCtrl;

    case INPUT_TYPE_PED:
        LOG_INPMGR("inputMgr.controllerFor: selected PED controller");
        return &pedCtrl;

    default:
        LOG_WARN("inputMgr.controllerFor: unsupported input type=%d",
                 (int)type);
        return NULL;
    }
}

/** Copy at most sourceCapacity bytes of readable text and always terminate dst.
 * memmove permits a source that overlaps the individual destination. */
static void copyText(char* dst, size_t capacity, const char* src,
                     size_t sourceCapacity) {
    size_t length = 0;

    /* Do not log text or per-character data (possibly sensitive input). */
    LOG_INPMGR("inputMgr.copyText: begin, dst=%p, capacity=%lu, "
               "sourcePresent=%d, sourceCapacity=%lu",
               (void*)dst, (unsigned long)capacity, (int)(src != NULL),
               (unsigned long)sourceCapacity);

    if (!dst || capacity == 0) {
        LOG_INPMGR(
            "inputMgr.copyText: skipped, destination absent or capacity zero");
        return;
    }

    if (src) {
        while (length < sourceCapacity && length < capacity - 1 &&
               src[length]) {
            ++length;
        }
        memmove(dst, src, length);
    }

    dst[length] = '\0';
    LOG_INPMGR("inputMgr.copyText: completed (text redacted)");
}

static void clearOtpInput(InputController* ctrl) {

    volatile char* p;
    size_t         i;

    if (!ctrl)
        return;

    p = ctrl->input;

    for (i = 0u; i < sizeof(ctrl->input); ++i)
        p[i] = 0;

    p = ctrl->finput;

    for (i = 0u; i < sizeof(ctrl->finput); ++i)
        p[i] = 0;

    LV_SET_TEXT(inputBox.textBox, "");

    LOG_INPMGR("InputMgr: OTP buffers cleared");
}

/** Adapter from a terminal input result to application state navigation. */
void inputComplete(InputResult result, void* userData) {
    const InputFinishCtx* ctx = (const InputFinishCtx*)userData;

    LOG_INPMGR("inputMgr.inputComplete: begin, result=%d, ctx=%p", (int)result,
               userData);

    if (!ctx) {
        LOG_WARN("inputMgr.inputComplete: ignored, context is NULL");
        return;
    }

    if (result != INPUT_RES_FINISHED && result != INPUT_RES_CANCELED) {
        LOG_INPMGR("inputMgr.inputComplete: ignored non-terminal result=%d",
                   (int)result);
        return;
    }

    /* Snapshot before navigation: the destination may reuse the shared context.
     */
    State* next = result == INPUT_RES_FINISHED ? ctx->onFinish : ctx->onCancel;
    CallBack_t callback     = ctx->cb;
    void*      callbackData = ctx->userData;

    LOG_INPMGR("inputMgr.inputComplete: snapshot, next=%p, hasCallback=%d, "
               "callbackData=%p",
               (void*)next, (int)(callback != NULL), callbackData);

    if (next) {
        LOG_INPMGR("inputMgr.inputComplete: navigating to state=%p",
                   (void*)next);
        SM_GOTO(next);
        LOG_INPMGR("inputMgr.inputComplete: navigation returned");
    } else {
        LOG_INPMGR("inputMgr.inputComplete: no destination state");
    }

    if (callback) {
        LOG_INPMGR("inputMgr.inputComplete: invoking completion callback");
        callback(callbackData);
        LOG_INPMGR("inputMgr.inputComplete: completion callback returned");
    } else {
        LOG_INPMGR("inputMgr.inputComplete: no completion callback");
    }

    LOG_INPMGR("inputMgr.inputComplete: end");
}

/** Adapter that invokes the application callback only on success. */
void inputCompleteCbOnFinish(InputResult result, void* userData) {
    const InputFinishCtx* ctx = (const InputFinishCtx*)userData;

    LOG_INPMGR("inputMgr.inputCompleteCbOnFinish: begin, result=%d, ctx=%p",
               (int)result, userData);

    if (!ctx) {
        LOG_WARN("inputMgr.inputCompleteCbOnFinish: ignored, context is NULL");
        return;
    }

    if (result != INPUT_RES_FINISHED && result != INPUT_RES_CANCELED) {
        LOG_INPMGR("inputMgr.inputCompleteCbOnFinish: non-terminal result=%d",
                   (int)result);
        return;
    }

    /* Snapshot before navigation: the destination may reuse the shared context.
     */
    State* next = result == INPUT_RES_FINISHED ? ctx->onFinish : ctx->onCancel;
    CallBack_t callback     = ctx->cb;
    void*      callbackData = ctx->userData;

    LOG_INPMGR("inputMgr.inputCompleteCbOnFinish: snapshot, next=%p, "
               "hasCallback=%d, callbackData=%p",
               (void*)next, (int)(callback != NULL), callbackData);

    if (next) {
        LOG_INPMGR("inputMgr.inputCompleteCbOnFinish: navigating to state=%p",
                   (void*)next);
        SM_GOTO(next);
        LOG_INPMGR("inputMgr.inputCompleteCbOnFinish: navigation returned");
    } else {
        LOG_INPMGR("inputMgr.inputCompleteCbOnFinish: no destination state");
    }

    if (result == INPUT_RES_FINISHED && callback) {
        LOG_INPMGR(
            "inputMgr.inputCompleteCbOnFinish: invoking success callback");
        callback(callbackData);
        LOG_INPMGR(
            "inputMgr.inputCompleteCbOnFinish: success callback returned");
    } else {
        LOG_INPMGR("inputMgr.inputCompleteCbOnFinish: callback skipped, "
                   "result=%d, registered=%d",
                   (int)result, (int)(callback != NULL));
    }

    LOG_INPMGR("inputMgr.inputCompleteCbOnFinish: end");
}

/** Refresh labels and reveal the input-screen objects. */
static void ui_show(void) {
    InputController* ctrl = manager.ctrl;

    if (!ctrl) {
        LOG_WARN("inputMgr.ui_show: skipped, controller is NULL");
        return;
    }

    LOG_INPMGR("inputMgr.ui_show: begin, type=%d, mode=%d, "
               "titlePresent=%d, infoPresent=%d",
               (int)ctrl->cfg.type, (int)ctrl->cfg.mode,
               (int)(ctrl->cfg.title != NULL), (int)(ctrl->cfg.info != NULL));

    /* UI receives the text; log does not. */
    LV_SET_TEXT(inputBox.textBox, ctrl->finput);
    LV_SET_TEXT(title, ctrl->cfg.title ? ctrl->cfg.title : "");
    LV_SET_TEXT(info, ctrl->cfg.info ? ctrl->cfg.info : "");
    ui_inBox_set_visible(&inputBox, true);
    LV_SHOW(ui_button_obj(&confirmBut));
    LV_SHOW(ui_button_obj(&cancelBut));
    LV_SHOW(title);
    LV_SHOW(info);

    LOG_INPMGR("inputMgr.ui_show: completed");
}

/** Hide the manager-owned UI. Safe to repeat after creation. */
static void ui_hide(void) {
    LOG_INPMGR("inputMgr.ui_hide: begin");

    ui_inBox_set_visible(&inputBox, false);
    LV_HIDE(ui_button_obj(&confirmBut));
    LV_HIDE(ui_button_obj(&cancelBut));
    LV_HIDE(title);
    LV_HIDE(info);

    LOG_INPMGR("inputMgr.ui_hide: completed");
}

/** Stop a successfully started provider exactly once and hide its screen. */
static void stopSession(void) {
    LOG_INPMGR("inputMgr.stopSession: begin, providerStarted=%d, ctrl=%p",
               (int)providerStarted, (void*)manager.ctrl);

    if (providerStarted) {
        providerStarted = false;
        LOG_INPMGR("inputMgr.stopSession: stopping provider");
        manager.ctrl->provider->stop();
        LOG_INPMGR("inputMgr.stopSession: provider stopped");
    } else {
        LOG_INPMGR(
            "inputMgr.stopSession: provider already stopped/not started");
    }

    ui_hide();
    LOG_INPMGR("inputMgr.stopSession: completed");
}

/** Remove borrowed completion/output references without erasing controller
 * data. */
static void detachRequest(void) {
    LOG_INPMGR("inputMgr.detachRequest: begin, hadCallback=%d, "
               "rawRegistered=%d, formattedRegistered=%d, outputCapacity=%u",
               (int)(manager.cb != NULL), (int)(manager.oraw != NULL),
               (int)(manager.oformated != NULL), (unsigned)manager.outlen);

    manager.cb        = NULL;
    manager.cbData    = NULL;
    manager.oraw      = NULL;
    manager.oformated = NULL;
    manager.outlen    = 0;

    LOG_INPMGR("inputMgr.detachRequest: completed");
}

static Error_t consumeOtpInput(InputController* ctrl) {

    size_t len;

    if (!ctrl || !ctrl->cfg.consume)
        return ERR_NULL_PARAMETER;

    len = 0u;

    while (len < sizeof(ctrl->input) && ctrl->input[len] != '\0') {

        ++len;
    }

    if (len >= sizeof(ctrl->input) || len < ctrl->cfg.minLen ||
        len > ctrl->cfg.maxLen) {

        return ERR_BAD_PARAMETER;
    }

    return ctrl->cfg.consume(ctrl->input, len, ctrl->cfg.cbData);
}

/** Finish once, clean up first, then notify. Timeout uses cfg.tocb when
 * present. A configured timeout callback replaces the ordinary callback, as in
 * the original API; otherwise timeout falls back to ordinary cancellation. */
static void finish(InputResult result, bool timedOut) {
    InPutComplete    callback;
    void*            callbackData;
    InputController* ctrl;
    Error_t          consumeResult;

    LOG_INPMGR("inputMgr.finish: begin, result=%d, timedOut=%d, "
               "active=%d, entered=%d, providerStarted=%d",
               (int)result, (int)timedOut, (int)active, (int)entered,
               (int)providerStarted);

    if (!active) {
        LOG_INPMGR("inputMgr.finish: ignored, request already inactive");
        return;
    }

    ctrl = manager.ctrl;

    active       = false;
    callback     = manager.cb;
    callbackData = manager.cbData;

    if (timedOut && manager.ctrl->cfg.tocb) {
        LOG_INPMGR("inputMgr.finish: selecting dedicated timeout callback");
        callback     = manager.ctrl->cfg.tocb;
        callbackData = manager.ctrl->cfg.cbData;
    } else {
        LOG_INPMGR("inputMgr.finish: using regular callback, timedOut=%d, "
                   "registered=%d",
                   (int)timedOut, (int)(callback != NULL));
    }

    if (ctrl->cfg.mode == INMD_ENTER_OTP) {

        /*
         * Sensitive input is consumed rather than
         * copied into an application output buffer.
         */
        if (result == INPUT_RES_FINISHED) {

            consumeResult = consumeOtpInput(ctrl);

            if (consumeResult != ERR_OK) {

                LOG_INPMGR("InputMgr: OTP processing failed rc=%d",
                           (int)consumeResult);

                result = INPUT_RES_FAILED;
            }
        }

        /*
         * Clear on success, failure, cancellation
         * and timeout, before invoking completion.
         */
        clearOtpInput(ctrl);

    } else if (result == INPUT_RES_FINISHED &&
               ctrl->cfg.type == INPUT_TYPE_KEYPAD) {

        copyText(manager.oraw, manager.outlen, ctrl->input,
                 sizeof(ctrl->input));

        copyText(manager.oformated, manager.outlen, ctrl->finput,
                 sizeof(ctrl->finput));
    } else {
        LOG_INPMGR("inputMgr.finish: output copy skipped, result=%d, type=%d",
                   (int)result, (int)manager.ctrl->cfg.type);
    }

    active  = false;
    entered = false;
    LOG_INPMGR("inputMgr.finish: detaching request and stopping session");
    detachRequest();
    stopSession();

    LOG_INPMGR("inputMgr.finish: cleanup completed, result=%d, timedOut=%d, "
               "callbackRegistered=%d",
               (int)result, (int)timedOut, (int)(callback != NULL));

    if (callback) {
        LOG_INPMGR("inputMgr.finish: invoking callback, result=%d",
                   (int)result);
        callback(result, callbackData);
        LOG_INPMGR("inputMgr.finish: callback returned");
    } else {
        LOG_INPMGR("inputMgr.finish: no callback to invoke");
    }

    LOG_INPMGR("inputMgr.finish: end");
}

/** Dispatch one real event; terminal results share the same cleanup path. */
static void handleEvent(InputEvent* event) {
    LOG_INPMGR("inputMgr.handleEvent: received, active=%d, entered=%d, "
               "providerStarted=%d, ctrl=%p, eventPresent=%d",
               (int)active, (int)entered, (int)providerStarted,
               (void*)manager.ctrl, (int)(event != NULL));

    if (!active || !entered || !providerStarted || !manager.ctrl || !event) {
        LOG_INPMGR("inputMgr.handleEvent: ignored, request not ready");
        return;
    }

    /* Never log event->keypad.key or PED event data. */
    LOG_INPMGR("inputMgr.handleEvent: dispatching inputUpdate, eventType=%d",
               (int)event->type);

    InputResult result = inputUpdate(manager.ctrl, event);
    LOG_INPMGR("inputMgr.handleEvent: inputUpdate returned result=%d",
               (int)result);

    // if (result == INPUT_RES_FINISHED) {
    //     ui_button_animate_press(&confirmBut);
    // } else if (result == INPUT_RES_CANCELED) {
    //     ui_button_animate_press(&cancelBut);
    // }

    if (result == INPUT_RES_FINISHED || result == INPUT_RES_CANCELED) {
        LOG_INPMGR("inputMgr.handleEvent: terminal result=%d, finishing",
                   (int)result);
        finish(result, false);
        return;
    }

    LOG_INPMGR("inputMgr.handleEvent: non-terminal event, refreshing UI");
    ui_show();
    LOG_INPMGR("inputMgr.handleEvent: completed");
}

/** Refresh keypad formatting with the existing no-key convention.
 * PED needs no synthetic event: its formatted buffer is reset before entry. */
static void refreshKeypad(void) {
    if (manager.ctrl && manager.ctrl->cfg.type == INPUT_TYPE_KEYPAD) {
        LOG_INPMGR("inputMgr.refreshKeypad: begin, sending KEY_NONE");

        InputEvent event   = {0};
        event.type         = INPUT_EV_KEYPAD;
        event.keypad.key   = KEY_NONE;
        InputResult result = inputUpdate(manager.ctrl, &event);

        LOG_INPMGR("inputMgr.refreshKeypad: completed, result=%d", (int)result);
    } else {
        LOG_INPMGR(
            "inputMgr.refreshKeypad: skipped, non-keypad/NULL controller");
    }
}

/** Start the selected provider on entry. Failed start must roll itself back. */
STATE_DEF_ENTER(Input) {
    LOG_INPMGR("inputMgr.ENTER: begin, active=%d, entered=%d, "
               "providerStarted=%d, ctrl=%p",
               (int)active, (int)entered, (int)providerStarted,
               (void*)manager.ctrl);

    entered = true;

    if (!active || !manager.ctrl) {
        LOG_WARN("inputMgr.ENTER: skipped, active=%d, controllerPresent=%d",
                 (int)active, (int)(manager.ctrl != NULL));
        return;
    }

    LOG_INPMGR("inputMgr.ENTER: starting provider, type=%d, mode=%d",
               (int)manager.ctrl->cfg.type, (int)manager.ctrl->cfg.mode);

    if (!manager.ctrl->provider->start()) {
        LOG_WARN("inputMgr.ENTER: provider start failed, canceling request");
        /* No ERROR result exists in the supplied enum. Preserve the public API.
         */
        finish(INPUT_RES_CANCELED, false);
        return;
    }

    providerStarted = true;
    LOG_INPMGR("inputMgr.ENTER: provider started successfully");

    refreshKeypad();
    ui_show();

    LOG_INPMGR("inputMgr.ENTER: completed, active=%d, entered=%d, "
               "providerStarted=%d",
               (int)active, (int)entered, (int)providerStarted);
}

/** An external state transition also releases the provider, without
 * notification. NOTE: cleanup in the original implementation is disabled. */
STATE_DEF_EXIT(Input) {
    LOG_INPMGR("inputMgr.EXIT: invoked, active=%d, entered=%d, "
               "providerStarted=%d, ctrl=%p",
               (int)active, (int)entered, (int)providerStarted,
               (void*)manager.ctrl);

    if (active || providerStarted) {
        LOG_WARN("inputMgr.EXIT: request/provider still active; "
                 "original EXIT cleanup is disabled");
    } else {
        LOG_INPMGR("inputMgr.EXIT: no active provider/request");
    }

    // active  = false;
    // entered = false;
    // detachRequest();
    // stopSession();
}

/** Forward keypad events only to an active keypad request. */
STATE_DEF_HANDLE(Input, KeypadEvent) {
    LOG_INPMGR("inputMgr.KEYPAD: event received, eventPresent=%d, "
               "controllerPresent=%d, active=%d, entered=%d",
               (int)(ev != NULL), (int)(manager.ctrl != NULL), (int)active,
               (int)entered);

    if (!ev || !manager.ctrl || manager.ctrl->cfg.type != INPUT_TYPE_KEYPAD) {
        LOG_INPMGR("inputMgr.KEYPAD: ignored, event/controller/type mismatch");
        return;
    }

    /* Do not log key values: keypad events may contain PIN digits. */
    InputEvent event = {0};
    event.type       = INPUT_EV_KEYPAD;
    event.keypad     = *ev;

    LOG_INPMGR("inputMgr.KEYPAD: forwarding event to input handler");
    handleEvent(&event);

    LOG_INPMGR("inputMgr.KEYPAD: refreshing state timeout");
    OOP_CALL(manager.state, updateTimeOut);
    LOG_INPMGR("inputMgr.KEYPAD: completed");
}

/** Forward PED events only to an active PED request. */
STATE_DEF_HANDLE(Input, PedEvent) {
    LOG_INPMGR("inputMgr.PED: event received, eventPresent=%d, "
               "controllerPresent=%d, active=%d, entered=%d",
               (int)(ev != NULL), (int)(manager.ctrl != NULL), (int)active,
               (int)entered);

    if (!ev || !manager.ctrl || manager.ctrl->cfg.type != INPUT_TYPE_PED) {
        LOG_INPMGR("inputMgr.PED: ignored, event/controller/type mismatch");
        return;
    }

    /* Do not log PED event data or any sensitive payload. */
    InputEvent event = {0};
    event.type       = INPUT_EV_PED;
    event.ped        = *ev;

    LOG_INPMGR("inputMgr.PED: forwarding event to input handler");
    handleEvent(&event);

    LOG_INPMGR("inputMgr.PED: refreshing state timeout");
    OOP_CALL(manager.state, updateTimeOut);
    LOG_INPMGR("inputMgr.PED: completed");
}

/** Timeout is terminal cancellation with the configured timeout callback
 * policy. */
STATE_DEF_HANDLE(Input, TimeOutEvent) {
    LOG_INPMGR("inputMgr.TIMEOUT: received, entered=%d, active=%d",
               (int)entered, (int)active);

    if (entered) {
        LOG_INPMGR("inputMgr.TIMEOUT: canceling request due to timeout");
        finish(INPUT_RES_CANCELED, true);
    } else {
        LOG_INPMGR("inputMgr.TIMEOUT: ignored, input state not entered");
    }

    LOG_INPMGR("inputMgr.TIMEOUT: completed");
}

/** Create the existing layout once; keep it hidden until state entry. */
static void ui_create(void) {
    LOG_INPMGR("inputMgr.ui_create: begin, screen=%p", (void*)disp()->screen);

    title = lv_label_create(disp()->screen);
    LV_SET_TEXT_FONT(title, FONT_20);
    LV_SET_TEXT_COLOR(title, COLOR_TEXT_PRIMARY);
    LV_SET_SIZE(title, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    LV_ALIGN(title, LV_ALIGN_CENTER, 0, -70);
    LOG_INPMGR("inputMgr.ui_create: title label created=%p", (void*)title);

    info = lv_label_create(disp()->screen);
    LV_SET_TEXT_FONT(info, FONT_16);
    LV_SET_TEXT_COLOR(info, COLOR_TEXT_SECONDARY);
    LV_SET_SIZE(info, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    LV_ALIGN(info, LV_ALIGN_CENTER, 0, -30);
    LOG_INPMGR("inputMgr.ui_create: information label created=%p", (void*)info);

    ui_inBox_create(&inputBox, disp()->screen);
    LV_ALIGN(inputBox.main, LV_ALIGN_CENTER, 0, 10);
    LOG_INPMGR("inputMgr.ui_create: input box created=%p",
               (void*)inputBox.main);

    ui_button_create(&confirmBut, disp()->screen);
    ui_button_set_text(&confirmBut, phraseGetDef(PHRASE_CONFIRM));
    ui_button_set_icon(&confirmBut, LV_SYMBOL_OK);
    ui_button_set_color(&confirmBut, lv_palette_main(LV_PALETTE_GREEN));
    LV_ALIGN(ui_button_obj(&confirmBut), LV_ALIGN_BOTTOM_RIGHT, -5, -10);
    LOG_INPMGR("inputMgr.ui_create: confirm button created");

    ui_button_create(&cancelBut, disp()->screen);
    ui_button_set_text(&cancelBut, phraseGetDef(PHRASE_CANCEL));
    ui_button_set_icon(&cancelBut, LV_SYMBOL_CLOSE);
    ui_button_set_color(&cancelBut, lv_palette_main(LV_PALETTE_RED));
    LV_ALIGN(ui_button_obj(&cancelBut), LV_ALIGN_BOTTOM_LEFT, 5, -10);
    LOG_INPMGR("inputMgr.ui_create: cancel button created");

    LV_SET_TEXT(inputBox.textBox, "");
    ui_hide();
    LOG_INPMGR("inputMgr.ui_create: completed; UI initially hidden");
}

/** Clear controller buffers and any provider-independent editing state. */
static void reset(InputType type) {
    LOG_INPMGR("inputMgr.reset: requested, type=%d", (int)type);

    InputController* ctrl = controllerFor(type);
    if (!ctrl) {
        LOG_WARN("inputMgr.reset: skipped, unsupported type=%d", (int)type);
        return;
    }

    if (ctrl->cb && ctrl->cb->reset) {
        LOG_INPMGR("inputMgr.reset: invoking controller reset");
        ctrl->cb->reset();
    } else {
        LOG_INPMGR("inputMgr.reset: no controller reset callback");
    }

    memset(ctrl->input, 0, sizeof(ctrl->input));
    memset(ctrl->finput, 0, sizeof(ctrl->finput));
    LOG_INPMGR("inputMgr.reset: controller buffers cleared");

    if (active && entered && ctrl == manager.ctrl) {
        LOG_INPMGR("inputMgr.reset: active controller, refreshing UI");
        ui_show();
    } else {
        LOG_INPMGR("inputMgr.reset: UI refresh skipped, active=%d, entered=%d, "
                   "isCurrent=%d",
                   (int)active, (int)entered, (int)(ctrl == manager.ctrl));
    }

    LOG_INPMGR("inputMgr.reset: completed");
}

/** Replace raw text without overflowing its fixed-size controller buffer. */
static void set(InputType type, const char* text) {
    LOG_INPMGR("inputMgr.set: requested, type=%d, textPresent=%d", (int)type,
               (int)(text != NULL));

    InputController* ctrl = controllerFor(type);
    size_t           capacity;

    if (!ctrl) {
        LOG_WARN("inputMgr.set: skipped, unsupported type=%d", (int)type);
        return;
    }

    capacity = sizeof(ctrl->input);
    if (ctrl == manager.ctrl && active && ctrl->cfg.maxLen < capacity) {
        capacity = (size_t)ctrl->cfg.maxLen + 1;
    }

    LOG_INPMGR("inputMgr.set: copying input, capacity=%lu, "
               "active=%d, entered=%d, providerStarted=%d",
               (unsigned long)capacity, (int)active, (int)entered,
               (int)providerStarted);

    copyText(ctrl->input, capacity, text, sizeof(ctrl->input) - 1);

    if (active && entered && providerStarted && ctrl == manager.ctrl) {
        LOG_INPMGR(
            "inputMgr.set: active request updated, refreshing formatting/UI");
        refreshKeypad();
        ui_show();
    } else {
        LOG_INPMGR("inputMgr.set: UI refresh skipped, isCurrent=%d",
                   (int)(ctrl == manager.ctrl));
    }

    LOG_INPMGR("inputMgr.set: completed (text redacted)");
}

/** Register buffers for this request; inactive calls cannot leave stale
 * pointers. */
static void commit(char* oraw, char* oformated, uint16_t len) {
    LOG_INPMGR("inputMgr.commit: begin, active=%d, rawPresent=%d, "
               "formattedPresent=%d, capacity=%u",
               (int)active, (int)(oraw != NULL), (int)(oformated != NULL),
               (unsigned)len);

    if (!active) {
        LOG_WARN("inputMgr.commit: ignored without an active request");
        return;
    }

    if (manager.ctrl->cfg.mode == INMD_ENTER_OTP) {

        LOG_INPMGR("InputMgr: OTP output copying not permitted");

        return;
    }

    manager.oraw      = len ? oraw : NULL;
    manager.oformated = len ? oformated : NULL;
    manager.outlen    = len;

    LOG_INPMGR("inputMgr.commit: completed, rawRegistered=%d, "
               "formattedRegistered=%d, capacity=%u",
               (int)(manager.oraw != NULL), (int)(manager.oformated != NULL),
               (unsigned)manager.outlen);
}

/** Configure one request. Formatting helpers may impose additional mode limits.
 */
static bool run(InputCfg* cfg, InPutComplete cb, void* cbData) {
    InputController* ctrl;

    LOG_INPMGR("inputMgr.run: request, cfg=%p, callbackRegistered=%d, "
               "callbackData=%p, initialized=%d, active=%d, entered=%d",
               (void*)cfg, (int)(cb != NULL), cbData, (int)initialized,
               (int)active, (int)entered);

    if (!cfg) {
        LOG_WARN("inputMgr.run: rejected, NULL configuration");
        return false;
    }

    LOG_INPMGR("inputMgr.run: config type=%d, mode=%d, minLen=%u, "
               "maxLen=%u, timeout=%lu",
               (int)cfg->type, (int)cfg->mode, (unsigned)cfg->minLen,
               (unsigned)cfg->maxLen, (unsigned long)cfg->timeout);

    if (active || entered) {
        LOG_WARN("inputMgr.run: rejected, prior request still active/entered");
        return false;
    }

    ctrl = controllerFor(cfg->type);
    if (!ctrl || !ctrl->provider || !ctrl->provider->start ||
        !ctrl->provider->stop || !ctrl->cb || !ctrl->cb->handle ||
        cfg->minLen > cfg->maxLen || cfg->maxLen >= INPUT_SIZE ||
        cfg->mode < INMD_ENTER_AMOUNT || cfg->mode >= INMD_ALL) {
        LOG_WARN(
            "inputMgr.run: rejected invalid config/controller: "
            "hasCtrl=%d, hasProvider=%d, hasStart=%d, hasStop=%d, "
            "hasHandler=%d, minLen=%u, maxLen=%u, mode=%d",
            (int)(ctrl != NULL), (int)(ctrl != NULL && ctrl->provider != NULL),
            (int)(ctrl != NULL && ctrl->provider != NULL &&
                  ctrl->provider->start != NULL),
            (int)(ctrl != NULL && ctrl->provider != NULL &&
                  ctrl->provider->stop != NULL),
            (int)(ctrl != NULL && ctrl->cb != NULL && ctrl->cb->handle != NULL),
            (unsigned)cfg->minLen, (unsigned)cfg->maxLen, (int)cfg->mode);
        return false;
    }

    if (cfg->mode == INMD_ENTER_OTP) {

        if (cfg->type != INPUT_TYPE_KEYPAD || !cfg->consume || !cb ||
            cfg->minLen == 0u) {

            LOG_INPMGR("InputMgr: invalid OTP configuration");

            return false;
        }
    }

    if (cfg->mode == INMD_ENTER_ALPHAB) {
        LOG_INPMGR("inputMgr.run: configuring alphanumeric input-box mode");
        ui_inBox_setMode(&inputBox, INPUT_MODE_GENERAL);
        ui_inBox_badge_set_visible(&inputBox, true);
    } else {
        LOG_INPMGR("inputMgr.run: configuring numeric input-box mode");
        ui_inBox_badge_set_visible(&inputBox, false);
        ui_inBox_setMode(&inputBox, INPUT_MODE_NUMBERS);
    }

    /* Copy first, allowing cfg to refer to this controller's existing cfg. */
    InputCfg request = *cfg;
    ctrl->cfg        = request;

    LOG_INPMGR("inputMgr.run: configuration copied, resetting controller");
    reset(request.type);

    LOG_INPMGR("inputMgr.run: detaching previous output/callback references");
    detachRequest();

    manager.ctrl   = ctrl;
    manager.input  = ctrl->input;
    manager.finput = ctrl->finput;
    manager.cb     = cb;
    manager.cbData = cbData;
    active         = true;

    LOG_INPMGR("inputMgr.run: request activated, ctrl=%p, type=%d, "
               "timeout=%lu",
               (void*)manager.ctrl, (int)request.type,
               (unsigned long)request.timeout);

    OOP_CALL(manager.state, setTimeOut, request.timeout);
    LOG_INPMGR("inputMgr.run: timeout configured; navigating to input state=%p",
               (void*)manager.state);

    statusBar()->setInfo(request.statusBarTitle);

    SM_GOTO(manager.state);
    LOG_INPMGR("inputMgr.run: state transition call returned");
    return true;
}

/** Lazily initialize the singleton; allocation failure remains retryable. */
InputMgr* inmgr(void) {
    LOG_INPMGR("inputMgr.inmgr: requested, initialized=%d", (int)initialized);

    if (initialized) {
        LOG_INPMGR("inputMgr.inmgr: returning existing singleton=%p",
                   (void*)&manager);
        return &manager;
    }

    LOG_INPMGR("inputMgr.inmgr: allocating state object");
    manager.state = MEM_ALLOC(sizeof(State));

    if (!manager.state) {
        LOG_WARN("inputMgr.inmgr: state allocation failed");
        return NULL;
    }

    LOG_INPMGR("inputMgr.inmgr: state allocated=%p, constructing",
               (void*)manager.state);
    OOP_CALL_CTOR(State, manager.state, NULL, "");

    manager.run                         = run;
    manager.set                         = set;
    manager.setDefault                  = set;
    manager.commit                      = commit;
    manager.reset                       = reset;
    manager.state->vtable.enter         = STATE_ENTER(Input);
    manager.state->vtable.exit          = STATE_EXIT(Input);
    manager.state->vtable.handleKeypad  = STATE_HANDLE(Input, KeypadEvent);
    manager.state->vtable.handlePed     = STATE_HANDLE(Input, PedEvent);
    manager.state->vtable.handleTimeout = STATE_HANDLE(Input, TimeOutEvent);

    LOG_INPMGR("inputMgr.inmgr: state and public methods configured");
    LOG_INPMGR("inputMgr.inmgr: initializing keypad controller");
    inputInit(&keypadCtrl);

    LOG_INPMGR("inputMgr.inmgr: initializing PED controller");
    inputInit(&pedCtrl);

    LOG_INPMGR("inputMgr.inmgr: creating UI");
    ui_create();

    initialized = true;
    LOG_INPMGR("inputMgr.inmgr: initialization completed, manager=%p, state=%p",
               (void*)&manager, (void*)manager.state);
    return &manager;
}

void updateInputModeIndicator(AlphabeticMode mode) {
    LOG_INPMGR("inputMgr.updateInputModeIndicator: setting mode=%d", (int)mode);
    ui_inBox_setMode(&inputBox, mode);
    LOG_INPMGR("inputMgr.updateInputModeIndicator: completed");
}
