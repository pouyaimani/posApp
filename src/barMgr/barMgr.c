#include "barMgr.h"

#include <stddef.h>
#include <string.h>

#include "display.h"
#include "logger.h"
#include "mylvgl.h"
#include "sys/sys.h"
#include "utility/utility.h"
#include "error.h"
#include "ui/bar.h"

/*
 * Integration requirements:
 *  - Include your project's State/SM header here if not already transitively
 *    included above. It supplies STATE_DEF_*, SM_GOTO and OOP_CALL* macros.
 *  - If your bar widget type is not `Bar`, change the declaration below.
 *  - ui_bar_create(..., NULL, NULL, min, max) assumes its native callback is
 *    optional. The manager delivers its own onChange callback after changes.
 */

static BarMgr manager;
static bool   initialized;
static bool   active;
static bool   entered;
static bool   widgetCreated;

static Bar         widget;
static BarCfg      request;
static int32_t     currentValue;
static BarComplete completeCb;
static void*       completeData;

static void inc(void);
static void dec(void);
static void updateValue(int32_t value);

static int32_t clampValue(int32_t value) {
    if (value < request.min)
        return request.min;
    if (value > request.max)
        return request.max;
    return value;
}

static void ui_hide_destroy(void) {
    if (!widgetCreated)
        return;
    widgetCreated = false;
    ui_bar_hide(&widget);
    ui_bar_destroy(&widget);
    memset(&widget, 0, sizeof(widget));
}

void barMgrHandleUiStep(bool increase, void* arg) {
    if (active && entered && widgetCreated) {
        updateValue(widget.value);

        /* Touch activity uses the same timeout refresh as keypad activity. */
        if (active)
            OOP_CALL(manager.state, updateTimeOut);
    }
}

static void ui_create_show(void) {
    memset(&widget, 0, sizeof(widget));
    ui_bar_create(&widget, disp()->screen, barMgrHandleUiStep, NULL,
                  request.min, request.max);
    widgetCreated = true;
    ui_bar_set_title(&widget, request.title ? request.title : "");
    ui_bar_set_value(&widget, currentValue);
    ui_bar_show(&widget);
}

/* Finish once. Release owned objects BEFORE invoking application callbacks. */
static void finish(BarResult result) {
    BarComplete cb;
    void*       cbData;
    int32_t     finalValue;

    if (!active)
        return;

    cb         = completeCb;
    cbData     = completeData;
    finalValue = currentValue;

    active = false;
    /* Remain in this State until the completion callback navigates away.
     * STATE_DEF_EXIT(Bar) will clear `entered`. Re-running in-place would
     * otherwise appear to succeed while the state machine skips re-entry. */
    completeCb         = NULL;
    completeData       = NULL;
    request.onChange   = NULL;
    request.changeData = NULL;

    ui_hide_destroy();

    /* Callback may call SM_GOTO or begin another request. */
    if (cb)
        cb(result, finalValue, cbData);
}

/* One internal path for set/inc/dec. Notify only after the visual value moves.
 */
static void updateValue(int32_t value) {
    int32_t    next;
    BarChanged changed;
    void*      changeData;

    if (!active)
        return;
    next = clampValue(value);
    if (next == currentValue)
        return;

    currentValue = next;
    /* A native +/- click has already updated the widget. Avoid a second
     * ui_bar_set_value call (and potential duplicate UI callbacks).
     * Programmatic set() still updates the UI when needed. */
    if (widgetCreated && widget.value != next) {
        ui_bar_set_value(&widget, next);
    }

    changed    = request.onChange;
    changeData = request.changeData;
    if (changed)
        changed(next, changeData);
}

static void set(int32_t value) { updateValue(value); }

static int32_t get(void) { return currentValue; }

static void inc(void) {
    if (!active || !entered || !widgetCreated)
        return;
    ui_bar_inc(&widget);
    /* Native ui_bar defines the increment step and end-stop behavior. */
    updateValue(widget.value);
}

static void dec(void) {
    if (!active || !entered || !widgetCreated)
        return;
    ui_bar_dec(&widget);
    updateValue(widget.value);
}

static bool isActive(void) { return active; }

STATE_DEF_ENTER(Bar) {
    entered = true;
    if (!active)
        return;
    ui_create_show();
}

/* External navigation cleans up silently, as with inputMgr request ownership.
 */
STATE_DEF_EXIT(Bar) {
    ui_hide_destroy();
    active             = false;
    entered            = false;
    completeCb         = NULL;
    completeData       = NULL;
    request.onChange   = NULL;
    request.changeData = NULL;
}

STATE_DEF_HANDLE(Bar, KeypadEvent) {
    if (!ev || !active || !entered)
        return;

    if (ev->key == KEY_UP) {
        inc();
    } else if (ev->key == KEY_DOWN) {
        dec();
    } else if (ev->key == KEY_ENTER) {
        finish(BAR_RES_FINISHED);
        return;
    } else if (ev->key == KEY_ESC) {
        finish(BAR_RES_CANCELED);
        return;
    }

    if (active)
        OOP_CALL(manager.state, updateTimeOut);
}

STATE_DEF_HANDLE(Bar, TimeOutEvent) {
    if (active && entered)
        finish(BAR_RES_CANCELED);
}

static bool run(const BarCfg* cfg, BarComplete cb, void* cbData) {
    if (!initialized || !manager.state || !cfg || active || entered ||
        cfg->min > cfg->max) {
        return false;
    }

    request      = *cfg;
    currentValue = clampValue(request.value);
    completeCb   = cb;
    completeData = cbData;
    active       = true;

    OOP_CALL(manager.state, setTimeOut, request.timeout);
    SM_GOTO(manager.state);
    return true;
}

BarMgr* barmgr(void) {
    if (initialized)
        return &manager;

    manager.state = MEM_ALLOC(sizeof(State));
    if (!manager.state) {
        LOG_WARN("barMgr: state allocation failed");
        return NULL;
    }

    OOP_CALL_CTOR(State, manager.state, NULL, "bar manager");
    manager.run      = run;
    manager.set      = set;
    manager.get      = get;
    manager.inc      = inc;
    manager.dec      = dec;
    manager.isActive = isActive;

    manager.state->vtable.enter         = STATE_ENTER(Bar);
    manager.state->vtable.exit          = STATE_EXIT(Bar);
    manager.state->vtable.handleKeypad  = STATE_HANDLE(Bar, KeypadEvent);
    manager.state->vtable.handleTimeout = STATE_HANDLE(Bar, TimeOutEvent);

    initialized = true;
    return &manager;
}
