#include "wifiEvent.h"
#include "eventFactory.h"
#include "eventIds.h"
#include "state.h"
#include "wifiMgr/wifiAutoPort.h"
#include "wifi.h"
#include "logger.h"

#include "networkMgr/networkMgr.h"

/* Generate the Wifi factory. */
EVENT_DEFINE_FACTORY(WifiEvent);
static void wifi_dispatchTo(Event* self, State* state) {

    const WifiEvent* ev = (const WifiEvent*)self;

    if (ev->generation != wifi()->getEventGeneration()) {

        LOG_TRACE("Wifi: stale event discarded");

        return;
    }

    /* Deliver valid events to the automatic connector first. */

    wifiAutoPortHandleEvent(ev);

    NetMgrConnResult_t result = networkMgr()->handleWifiEvent(ev);

    if (result == NET_MGR_CONN_IGNORED) {

        OOP_CALL(state, handleWifi, self);
    }
}

OOP_CTOR(WifiEvent) { self->base.vtable.dispatchTo = wifi_dispatchTo; }

void wifiEventRegister(void) { EVENT_REGISTER(SM_EVENT_WIFI, WifiEvent); }