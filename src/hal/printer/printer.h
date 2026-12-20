#ifndef PRINTER_H_
#define PRINTER_H_

#include "oop.h"
#include <stdint.h>
#include "error.h"

#define PRINTER_WIDTH_PIX 384

typedef enum PrinterGrayLevel_t {
    PRNT_GRAY_LVL_LOW,
    PRNT_GRAY_LVL_MEDIUM,
    PRNT_GRAY_LVL_HIGH
} PrinterGrayLevel_t;

typedef enum PrinterStatus_t {
    PRNT_STAT_READY,
    PRNT_STAT_BUSY,
    PRNT_STAT_NO_PAPER,
    PRNT_STAT_OVER_HEAT,
    PRNT_STAT_OTHER
} PrinterStatus_t;

typedef enum { PRINT_BG_WHITE = 0, PRINT_BG_BLACK } PrintBg;

OOP_DECLARE_CLASS(Printer)

OOP_VTABLE(Printer) {
    OOP_IMETHOD(PrinterErr_t, Printer, drvInit);
    OOP_IMETHOD(PrinterErr_t, Printer, open);
    OOP_IMETHOD(PrinterErr_t, Printer, close);

    OOP_IMETHOD(PrinterErr_t, Printer, waitDone, uint32_t);

    OOP_IMETHOD(PrinterErr_t, Printer, setGray, PrinterGrayLevel_t);
    OOP_IMETHOD(PrinterGrayLevel_t, Printer, getGray);
    OOP_IMETHOD(PrinterStatus_t, Printer, getStatus, bool close);
    OOP_IMETHOD(PrinterErr_t, Printer, printBmp, uint8_t*, uint16_t, uint16_t,
                PrintBg);
    OOP_IMETHOD(PrinterErr_t, Printer, rawPrint);
};

OOP_CLASS(Printer) {
    OOP_IMPLEMENTS(Printer);
    OOP_METHOD(PrinterErr_t, init);
    OOP_METHOD(PrinterErr_t, finish);
    OOP_METHOD(PrinterErr_t, print, uint8_t*, uint16_t, uint16_t, PrintBg bg);
    uint32_t        offset;
    PrinterStatus_t status;
    PrinterErr_t    error;
};

OOP_CTOR(Printer);

Printer* printer(void);

#endif