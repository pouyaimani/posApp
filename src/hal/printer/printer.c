#include "printer.h"
#include <stdbool.h>
#include "logger.h"
#include "sys/sys.h"
#include "error.h"

#define PRINTER_TIMEOUT_MS 10000U

Printer* __printer;

#ifdef DEVICE_TRENDITT3RTOS
#include "t3Rtos/printer_t3Rtos.h"

static void constructT3Rtos(void) {
    LOG_PRNT("Printer: constructing T3Rtos instance");

    static PrinterT3Rtos obj;

    __printer = (Printer*)&obj;

    OOP_CALL_CTOR(Printer, __printer);
    OOP_CALL_CTOR(PrinterT3Rtos, &obj);

    LOG_PRNT("Printer: T3Rtos instance constructed");
}

#endif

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
        LOG_ERROR("Printer: initializing failed -> open failed, err=%d",
                  (int)err);
        goto cleanup;
    }
    err = OOP_CALL(__printer, setGray, PRNT_GRAY_LVL_MEDIUM);

    if (err != PRNT_ERR_OK) {
        LOG_ERROR("Printer: setting gray level failed, err=%d", (int)err);
        goto cleanup;
    }

    LOG_PRNT("Printer: initializing driver");

    err = OOP_CALL(__printer, drvInit);
    if (err != PRNT_ERR_OK) {
        LOG_ERROR("Printer: initializing driver failed, err=%d", (int)err);
        goto cleanup;
    }

cleanup:
    {
        LOG_PRNT("Printer: initialization failed; "
                 "closing device, err=%d",
                 (int)err);

        PrinterErr_t closeErr = OOP_CALL(__printer, close);

        if (closeErr != PRNT_ERR_OK) {
            LOG_PRNT("Printer: cleanup failed, err=%d", (int)closeErr);
        } else {
            LOG_PRNT("Printer: cleanup completed successfully");
        }
    }

    return err;
}

// static PrinterErr_t init(void) {
//     LOG_PRNT("Printer: initialization requested");

//     PrinterStatus_t status = OOP_CALL(__printer, getStatus, false);

//     LOG_PRNT("Printer: initial status = %d", (int)status);

//     PrinterErr_t err = statusToErr(status);

//     if (err != PRNT_ERR_OK) {
//         LOG_PRNT("Printer: initialization rejected; "
//                  "printer not ready, status=%d, err=%d",
//                  (int)status, (int)err);
//         OOP_CALL(__printer, close);

//         return err;
//     }

//     LOG_PRNT("Printer: opening device");

//     // err = OOP_CALL(__printer, open);

//     // if (err != PRNT_ERR_OK) {
//     //     LOG_PRNT("Printer: open failed, err=%d", (int)err);
//     //     return err;
//     // }

//     LOG_PRNT("Printer: device opened successfully");

//     LOG_PRNT("Printer: initializing driver");

//     OOP_CALL(__printer, drvInit);

//     LOG_PRNT("Printer: setting gray level=%d", (int)PRNT_GRAY_LVL_LOW);

//     err = OOP_CALL(__printer, setGray, PRNT_GRAY_LVL_MEDIUM);

//     if (err != PRNT_ERR_OK) {
//         LOG_PRNT("Printer: setting gray level failed, err=%d", (int)err);

//         goto cleanup;
//     }

//     LOG_PRNT("Printer: initialization completed successfully");

//     return PRNT_ERR_OK;

// cleanup:
//     {
//         LOG_PRNT("Printer: initialization failed; "
//                  "closing device, err=%d",
//                  (int)err);

//         PrinterErr_t closeErr = OOP_CALL(__printer, close);

//         if (closeErr != PRNT_ERR_OK) {
//             LOG_PRNT("Printer: cleanup failed, err=%d", (int)closeErr);
//         } else {
//             LOG_PRNT("Printer: cleanup completed successfully");
//         }
//     }

//     return err;
// }

static PrinterErr_t finish(void) {
    LOG_PRNT("Printer: finish requested");

    LOG_PRNT("Printer: waiting for completion, timeout=%lu ms",
             (unsigned long)PRINTER_TIMEOUT_MS);

    // PrinterErr_t err = OOP_CALL(__printer, waitDone, PRINTER_TIMEOUT_MS);

    // if (err != PRNT_ERR_OK) {
    //     LOG_PRNT("Printer: waiting for completion failed, err=%d; "
    //              "device remains open",
    //              (int)err);

    //     return err;
    // }

    LOG_PRNT("Printer: printing completed");
    LOG_PRNT("Printer: closing device");

    PrinterErr_t err = OOP_CALL(__printer, close);

    if (err != PRNT_ERR_OK) {
        LOG_PRNT("Printer: close failed, err=%d", (int)err);
        return err;
    }

    LOG_PRNT("Printer: finish completed successfully");

    return PRNT_ERR_OK;
}

static PrinterErr_t print(uint8_t* src, uint16_t width, uint16_t height,
                          PrintBg bg) {
    LOG_PRNT("Printer: print requested; "
             "src=%p, width=%u, height=%u, bg=%d",
             (void*)src, (unsigned int)width, (unsigned int)height, (int)bg);

    uint32_t start = GET_TICK();

    LOG_PRNT("Printer: start time =%lu", start);

    PrinterStatus_t status = OOP_CALL(__printer, getStatus, false);

    LOG_PRNT("Printer: current status=%d", (int)status);

    PrinterErr_t err = statusToErr(status);

    if (err != PRNT_ERR_OK) {
        LOG_PRNT("Printer: print rejected; "
                 "printer not ready, status=%d, err=%d",
                 (int)status, (int)err);

        return err;
    }

    LOG_PRNT("Printer: get status and open time =%lu", GET_TICK() - start);

    LOG_PRNT("Printer: submitting bitmap to driver");

    err = OOP_CALL(__printer, printBmp, src, width, height, bg);

    LOG_PRNT("Printer: print time =%lu", GET_TICK() - start);

    if (err != PRNT_ERR_OK) {
        LOG_PRNT("Printer: bitmap submission failed, err=%d", (int)err);

        return err;
    }

    LOG_PRNT("Printer: bitmap submitted successfully");

    return PRNT_ERR_OK;
}

OOP_CTOR(Printer) {
    LOG_PRNT("Printer: constructing base instance");

    self->print  = print;
    self->init   = init;
    self->finish = finish;
}

Printer* printer(void) {
#ifdef DEVICE_TRENDITT3RTOS
    CALL_ONCE(constructT3Rtos(););
#else
#error Device printer is undefined. Make sure correct device is chosen and its printer driver is developed.
#endif

    return __printer;
}