#ifndef CORE_H
#define CORE_H

#include "oop.h"

#include <stddef.h>
#include <stdbool.h>

// #define STM_LOG_ENABLE

#define CORE_EVENT_QUEUE_CAPACITY 2

#ifdef STM_LOG_ENABLE
#define STM_LOG(...) LOG_TRACE(__VA_ARGS__)
#else
#define STM_LOG(...) ;
#endif

OOP_DECLARE_CLASS(State);
OOP_DECLARE_CLASS(Event);

/* Callback type */
typedef void (*CoreCallback)(void);

OOP_CLASS(Core) {
    OOP_METHOD(void, exec);
    OOP_METHOD(void, init, State*);
    OOP_METHOD(void, runCycle);
    OOP_METHOD(bool, raiseEvent, Event*);
    OOP_METHOD(void, goTo, State*);
    OOP_METHOD(void, goToSub, State*);
    OOP_METHOD(void, registerCallback, CoreCallback cb);
    State* current;
    State* next;

    Event*       queue[CORE_EVENT_QUEUE_CAPACITY];
    size_t       qsize;
    CoreCallback callbacks[16];
    size_t       cbSize;
};

OOP_CTOR(Core);

/* singleton */
Core* smCore(void);

#endif
