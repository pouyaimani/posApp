#ifndef MERCHANT_H_
#define MERCHANT_H_

#include "core/stateMachine/state.h"
#include <stdbool.h>
#include "common.h"

OOP_CLASS(Connections) { OOP_EXTENDS(State); };

OOP_CTOR(Connections, State* parent, const char* name);

OOP_CLASS(Settings) { OOP_EXTENDS(State); };

OOP_CTOR(Settings, State* parent, const char* name);

typedef enum {
    FIXED_AMNT_DIS = 0,
    FIXED_AMNT_LISTS,
    FIXED_AMNT_SINGLE,
    FIXED_AMNT_VARIANT,
    FIXED_AMNT_ALL
} FixedAmntItem_t;

void onMerchant();
void onOtherProejects();
void onReports();
void onSettings();
void onSettingsWithCb(CallBack_t cb);

#endif