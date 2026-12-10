#ifndef PRINTER_T3RTOS_H_
#define PRINTER_T3RTOS_H_

#ifdef DEVICE_TRENDITT3RTOS

#include "../printer.h"

OOP_CLASS(PrinterT3Rtos) {
    OOP_EXTENDS(Printer);

    PrinterGrayLevel_t grayLevel;
};

OOP_CTOR(PrinterT3Rtos);

#endif

#endif