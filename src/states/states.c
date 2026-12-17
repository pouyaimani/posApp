#include "states.h"
#include "sys/sys.h"
#include "supporter.h"
#include "merchant/merchant.h"
#include "supervisor/supervisor.h"
#include "supervisor/upgrade.h"

static Startup*     startup;
static Idle*        idle;
static CardHolder*  cardHolder;
static Dialogue*    dialogue;
static FixedAmount* fixedAmount;
static Connections* connection;
static Upgrade*     upgrade;

void createAllStates() {
    idle = MEM_ALLOC(sizeof(Idle));
    OOP_CALL_CTOR(Idle, idle, startup, "idle");

    cardHolder = MEM_ALLOC(sizeof(CardHolder));
    OOP_CALL_CTOR(CardHolder, cardHolder, idle, "card holder");

    dialogue = MEM_ALLOC(sizeof(Dialogue));
    OOP_CALL_CTOR(Dialogue, dialogue, idle, "dialogue");

    fixedAmount = MEM_ALLOC(sizeof(FixedAmount));
    OOP_CALL_CTOR(FixedAmount, fixedAmount, idle, "fixed Amount");

    connection = MEM_ALLOC(sizeof(Connections));
    OOP_CALL_CTOR(Connections, connection, idle, "connections");

    upgrade = MEM_ALLOC(sizeof(Upgrade));
    OOP_CALL_CTOR(Upgrade, upgrade, idle, "Upgrade");
}

State* getStartup() {
    CALL_ONCE(startup = MEM_ALLOC(sizeof(Startup));
              OOP_CALL_CTOR(Startup, startup, NULL, "startup"););
    return (State*)startup;
}

State* getState(StateId_t id) {
    switch (id) {
    case STATE_ID_START_UP:
        return (State*)startup;
    case STATE_ID_IDLE:
        return (State*)idle;
    case STATE_ID_CARD_HOLDER:
        return (State*)cardHolder;
    case STATE_ID_DIALOGUE:
        return (State*)dialogue;
    case STATE_ID_FIXED_AMOUNT:
        return (State*)fixedAmount;
    case STATE_ID_CONNECTIONS:
        return (State*)connection;
    case STATE_ID_UPGRADE:
        return (State*)upgrade;
    default:
        break;
    }
}

void GOTO_DIAL(State* prev, State* next, const char* title, const char* body,
               CallBack_t cb, void* data) {
    OOP_CALL(getState(STATE_ID_DIALOGUE), setNext, next);
    OOP_CALL(getState(STATE_ID_DIALOGUE), setPrev, prev);
    Dialogue* dial = (Dialogue*)getState(STATE_ID_DIALOGUE);
    dial->setTitle(title);
    dial->setBody(body);
    dial->cb     = cb;
    dial->cbData = data;
    SM_GOTO(getState(STATE_ID_DIALOGUE));
}