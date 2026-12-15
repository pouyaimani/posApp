#ifndef EVENT_POOL_H
#define EVENT_POOL_H

#include "eventAll.h"

typedef union {
    Event        base;
    TimeOutEvent TimeOutEvent;
    KeypadEvent  KeypadEvent;
    MagEvent     MagEvent;
    WifiEvent    WifiEvent;
    CellEvent    CellEvent;
    PedEvent     PedEvent;
    PiccEvent    PiccEvent;
} EventPoolSlot;

EventPoolSlot* eventPoolAcquire(void);

#endif