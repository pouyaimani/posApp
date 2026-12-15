#include "core.h"
#include "state.h"
#include "event.h"
#include "eventIds.h"
#include <stdlib.h>
#include "logger.h"
#include "sys/sys.h"
#include "common.h"
#include "error.h"

Core __core;

static void init(State* initial) {
    STM_LOG("SM: initialization starts.");
    RETURN_IF_NULL(initial, ;);
    __core.current        = initial;
    __core.current->inner = STATE_ENTRY;
}

static void raiseEvent(Event* ev) {
    if (!ev)
        return;

    if (!ev->target)
        ev->target = __core.current;

    if (!ev->target) {
        LOG_ERROR("SM: Event has no target.");
        eventRelease(ev);
        return;
    }

    if (__core.qsize >= sizeof(__core.queue) / sizeof(__core.queue[0])) {

        LOG_ERROR("SM: Event queue is full.");
        eventRelease(ev);
        return;
    }

    __core.queue[__core.qsize++] = ev;
}

static void goTo(State* next) {
    RETURN_IF_NULL(next, ;);
    __core.current->inner = STATE_EXIT;
    __core.next           = next;
}

static void goToSub(State* next) {
    RETURN_IF_NULL(next, ;);
    __core.current->inner = STATE_SUBSTATE;
    __core.next           = next;
}

static void freeQ() {
    for (size_t i = 0; i < __core.qsize;) {
        Event* ev = __core.queue[i];
        if (ev->target == __core.current) {
            eventRelease(ev);
            __core.queue[i] = __core.queue[--__core.qsize];
        } else {
            i++;
        }
    }
}

static bool handleStateTimer(void* data, void* context) {
    VAR_UNUSED(context);
    StateTimer_t* timer = (StateTimer_t*)data;
    uint32_t      tick  = GET_TICK();
    if (tick > timer->ctime + timer->timeOut) {
        if (timer->timerCb) {
            timer->timerCb(timer->timerCbData);
        } else {
            LOG_ERROR("timer callback is not found.");
        }
        timer->ctime = GET_TICK();
    }
    return true;
}

static bool resetStateTimer(void* data, void* context) {
    VAR_UNUSED(context);
    StateTimer_t* timer = (StateTimer_t*)data;
    timer->ctime        = GET_TICK();
    return true;
}

static void runCycle() {
    State* s = __core.current;

    switch (s->inner) {
    case STATE_ENTRY:
        STM_LOG("SM: on entry to %s %s", s->name, " state.");
        s->inner = STATE_EVENT;
        OOP_CALL(s, enter);
        s->entranceTime = GET_TICK();
        s->timeOutRef   = s->entranceTime;
        if (s->isTimerEn) {
            list_foreach(s->timerList, resetStateTimer, NULL);
        }
        break;

    case STATE_EVENT:
        for (size_t i = 0; i < __core.qsize;) {
            if (s->inner != STATE_EVENT) {
                break;
            }

            Event* ev = __core.queue[i];

            if (ev->target == s) {
                OOP_CALL(ev, dispatchTo, s);
                eventRelease(ev);
                __core.queue[i] = __core.queue[--__core.qsize];
            } else {
                ++i;
            }
        }

        if (s->inner != STATE_EVENT) {
            break;
        }

        if (s->timeout) {
            uint32_t tick = GET_TICK();
            if (tick > s->timeOutRef + s->timeout) {
                STM_LOG("SM: state [%s%s%s] time out trigged. timeout = %lu, "
                        "tick = %lu, timeOutRef = %lu",
                        LOG_COLOR_RED, s->name, LOG_COLOR_RESET, s->timeout,
                        tick, s->timeOutRef);
                s->timeOutRef    = tick;
                TimeOutEvent* ev = createEvent(SM_EVENT_TIME_OUT);
                RETURN_IF_NULL(ev, ;);
                OOP_CALL((Event*)ev, dispatchTo, s);
                eventRelease(ev);
            }
        }

        if (s->inner != STATE_EVENT) {
            break;
        }

        if (s->isTimerEn) {
            list_foreach(s->timerList, handleStateTimer, NULL);
        }
        break;

    case STATE_EXIT:
        STM_LOG("SM: on exit from %s %s", s->name, " state.");
        OOP_CALL(s, exit);
        freeQ();
        s->inner       = STATE_ENTRY;
        __core.current = __core.next;
        break;

    case STATE_SUBSTATE:
        STM_LOG("SM: on substate to ", s->name, " state.");
        OOP_CALL(s, exit);
        freeQ();
        s->inner       = STATE_EVENT;
        __core.current = __core.next;
        break;
    }
}

static void exec() {
    STM_LOG("SM: starts execution.");
    while (1) {
        runCycle();
        for (size_t i = 0; i < __core.cbSize; ++i) {
            __core.callbacks[i]();
        }
    }
}

void registerCallback(CoreCallback cb) {
    STM_LOG("SM: new callback is registring, cb adress = %d", cb);
    if (__core.cbSize < 16) {
        STM_LOG("SM: new callback is registered.");
        __core.callbacks[__core.cbSize++] = cb;
    } else {
        LOG_FATAL("SM: registering callback failed: queue is full.");
    }
}

OOP_CTOR(Core) {
    STM_LOG("SM: core constructor, core address = %d", &__core);
    __core.init             = init;
    __core.exec             = exec;
    __core.goTo             = goTo;
    __core.goToSub          = goToSub;
    __core.raiseEvent       = raiseEvent;
    __core.runCycle         = runCycle;
    __core.registerCallback = registerCallback;
    __core.current          = NULL;
    __core.next             = NULL;
    __core.qsize            = 0;
    __core.cbSize           = 0;

    eventInit();

    toEventRegister();
}

Core* smCore(void) {
    CALL_ONCE(OOP_CALL_CTOR(Core, &__core););
    return &__core;
}