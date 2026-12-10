#include "printer.h"
#include <stdbool.h>
#include "logger.h"
#include "sys/sys.h"
#include "error.h"

Printer* __printer;

#ifdef DEVICE_TRENDITT3RTOS
#include "t3Rtos/printer_t3Rtos.h"

static void constructT3Rtos() {
    static PrinterT3Rtos obj;
    __printer = (Printer*)&obj;
    OOP_CALL_CTOR(Printer, __printer);
    OOP_CALL_CTOR(PrinterT3Rtos, &obj);
}

#endif

#define PRINTER_TIMEOUT_MS 10000U

static PrinterErr_t statusToErr(PrinterStatus_t status) {
    switch (status) {
    case PRNT_STAT_READY:
        return PRNT_ERR_OK;

    case PRNT_STAT_BUSY:
        return PRNT_ERR_BUSY;

    case PRNT_STAT_NO_PAPER:
        return PRNT_ERR_NO_PAPER;

    case PRNT_STAT_OVER_HEAT:
        return PRNT_ERR_OVER_HEAT;

    case PRNT_STAT_OTHER:
    default:
        return PRNT_ERR_NOK;
    }
}

static PrinterErr_t init(void) {
    PrinterErr_t err = OOP_CALL(__printer, open);

    if (err != PRNT_ERR_OK) {
        return err;
    }

    PrinterStatus_t status = OOP_CALL(__printer, getStatus);

    err = statusToErr(status);

    if (err != PRNT_ERR_OK) {
        goto cleanup;
    }

    OOP_CALL(__printer, drvInit);

    err = OOP_CALL(__printer, setGray, PRNT_GRAY_LVL_LOW);

    if (err != PRNT_ERR_OK) {
        goto cleanup;
    }

    return PRNT_ERR_OK;

cleanup:
    {
        PrinterErr_t closeErr = OOP_CALL(__printer, close);

        if (closeErr != PRNT_ERR_OK) {
            LOG_TRACE("Printer: cleanup failed, err = %d", closeErr);
        }
    }

    return err;
}

static PrinterErr_t finish(void) {
    PrinterErr_t err = OOP_CALL(__printer, waitDone, PRINTER_TIMEOUT_MS);

    if (err != PRNT_ERR_OK) {
        return err;
    }

    return OOP_CALL(__printer, close);
}

static PrinterErr_t print(uint8_t* src, uint16_t width, uint16_t height,
                          PrintBg bg) {
    PrinterStatus_t status = OOP_CALL(__printer, getStatus);

    LOG_TRACE("Printer: status = %d", status);

    PrinterErr_t err = statusToErr(status);

    if (err != PRNT_ERR_OK) {
        return err;
    }

    return OOP_CALL(__printer, printBmp, src, width, height, bg);
}

OOP_CTOR(Printer) {
    self->print  = print;
    self->init   = init;
    self->finish = finish;
}

Printer* printer() {
    CALL_ONCE(
#ifdef DEVICE_TRENDITT3RTOS
        constructT3Rtos();
#else
#error Deivce printer is undefined. Make sure correct device is chosen and its printer driver is developed.
#endif
    );
    return __printer;
}