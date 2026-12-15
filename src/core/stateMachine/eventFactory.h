#ifndef EVENT_FACTORY_H
#define EVENT_FACTORY_H

#include "eventPool.h"

#define EVENT_DEFINE_FACTORY(Type)                                             \
    static Event* Type##_factory(void) {                                       \
        EventPoolSlot* slot = eventPoolAcquire();                              \
        if (!slot)                                                             \
            return NULL;                                                       \
                                                                               \
        Type* ev = &slot->Type;                                                \
                                                                               \
        *ev = (Type){0};                                                       \
                                                                               \
        OOP_CALL_CTOR(Event, (Event*)ev);                                      \
        OOP_CALL_CTOR(Type, ev);                                               \
                                                                               \
        return (Event*)ev;                                                     \
    }

#define EVENT_REGISTER(Id, Type) eventRegister((Id), Type##_factory)

#endif