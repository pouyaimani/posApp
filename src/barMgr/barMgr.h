#ifndef BAR_MGR_H
#define BAR_MGR_H

#include <stdbool.h>
#include <stdint.h>

#include "ui/bar.h"
#include "state.h"

/*
 * Use the State declaration from your state-machine header if its struct tag
 * differs from "State". This matches the State* interface used by inputMgr.
 */
typedef struct State State;

typedef enum { BAR_RES_FINISHED, BAR_RES_CANCELED } BarResult;

/* This is a manager callback, NOT the native ui_bar callback type. */
typedef void (*BarChanged)(int32_t value, void* userData);
typedef void (*BarComplete)(BarResult result, int32_t value, void* userData);

typedef struct {
    const char* title; /* Borrowed; must stay valid for the request. */
    int32_t     min;
    int32_t     max;
    int32_t     value;
    uint32_t    timeout;  /* Same units/policy as State.setTimeOut. */
    BarChanged  onChange; /* Optional live value-change notification. */
    void*       changeData;
} BarCfg;

typedef struct BarMgr {
    State* state; /* Manager-owned state, analogous to InputMgr.state. */

    bool (*run)(const BarCfg* cfg, BarComplete cb, void* cbData);
    void (*set)(int32_t value);
    int32_t (*get)(void);
    void (*inc)(void);
    void (*dec)(void);
    bool (*isActive)(void);
} BarMgr;

/* Lazily construct one manager/state. Returns NULL if allocation fails. */
BarMgr* barmgr(void);

#endif /* BAR_MGR_H */
