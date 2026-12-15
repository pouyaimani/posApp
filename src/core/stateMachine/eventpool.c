#include "eventPool.h"
#include "logger.h"

#include <stdint.h>
#include <stddef.h>

#include "core.h"

#define EVENT_POOL_CAPACITY (CORE_EVENT_QUEUE_CAPACITY + 1)

#if EVENT_POOL_CAPACITY > 32 || EVENT_POOL_CAPACITY < 1
#error "Invalid event pool capacity"
#endif

static EventPoolSlot pool[EVENT_POOL_CAPACITY];
static uint32_t      usedMask = 0;

EventPoolSlot* eventPoolAcquire(void) {
    for (size_t i = 0; i < EVENT_POOL_CAPACITY; ++i) {

        uint32_t mask = UINT32_C(1) << i;

        if (!(usedMask & mask)) {
            usedMask |= mask;
            return &pool[i];
        }
    }

    LOG_ERROR("SM: Event pool is exhausted.");

    return NULL;
}

void eventRelease(Event* ev) {
    if (!ev)
        return;

    for (size_t i = 0; i < EVENT_POOL_CAPACITY; ++i) {

        if ((void*)ev != (void*)&pool[i])
            continue;

        uint32_t mask = UINT32_C(1) << i;

        if (!(usedMask & mask)) {
            LOG_ERROR("SM: Event already released.");
            return;
        }

        usedMask &= ~mask;

        return;
    }

    LOG_ERROR("SM: Invalid event pointer.");
}