#ifndef SUPERVISOR_H_
#define SUPERVISOR_H_

#include "state.h"
#include <stdbool.h>

OOP_CLASS(Supervisor) { OOP_EXTENDS(State); };

OOP_CTOR(Supervisor, State* parent, const char* name);

#endif