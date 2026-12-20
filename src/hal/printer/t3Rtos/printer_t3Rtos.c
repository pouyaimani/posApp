#ifdef DEVICE_TRENDITT3RTOS

#include "printer_t3Rtos.h"
#include "posplatform.h"
#include "sdkPrint.h"
#include "logger.h"
#include "lvgl.h"
#include <stdbool.h>
#include "sys/sys.h"

#define T3_GRAY_LOW    0U
#define T3_GRAY_MEDIUM 1U
#define T3_GRAY_HIGH   2U

#define PRINTER_POLL_INTERVAL_MS 10U

static bool isOpen = false;

/******************************************************************
 *                    Status and error translation
 ******************************************************************/

static PrinterStatus_t translateDdiStatus(s32 st) {
    switch (st) {
    case PRN_FREE:
        return PRNT_STAT_READY;

    case PRN_PRINTING:
        return PRNT_STAT_BUSY;

    case PRN_NO_PAPER:
        return PRNT_STAT_NO_PAPER;

    case PRN_OVER_TEMP:
        return PRNT_STAT_OVER_HEAT;

    case PRN_PRINTERERR:
        return PRNT_STAT_OTHER;

    default:
        LOG_PRNT("Printer T3Rtos: unknown DDI status=%ld", (long)st);

        return PRNT_STAT_OTHER;
    }
}

static PrinterErr_t translateDdiErr(s32 ret) {
    switch (ret) {
    case DDI_OK:
        return PRNT_ERR_OK;

    case DDI_ETIMEOUT:
        return PRNT_ERR_TIME_OUT;

    case DDI_EBUSY:
    case DDI_EWOULD_BLOCK:
        return PRNT_ERR_BUSY;

    case DDI_EINVAL:
        return PRNT_ERR_INPUT;

    case DDI_EHIGHTEMP:
        return PRNT_ERR_OVER_HEAT;

    default:
        LOG_PRNT("Printer T3Rtos: unmapped DDI error=%ld", (long)ret);

        return PRNT_ERR_NOK;
    }
}

/******************************************************************
 *                      Driver initialization
 ******************************************************************/

static PrinterErr_t drvInit(Printer* dev) {
    (void)dev;

    LOG_PRNT("Printer T3Rtos: driver initialization requested");
    LOG_PRNT("Printer T3Rtos: driver initialization completed");

    return PRNT_ERR_OK;
}

/******************************************************************
 *                      Device open / close
 ******************************************************************/

static PrinterErr_t tryOpening() {
    s32 ret = ddi_thmprn_open();
    return translateDdiErr(ret);
}

#define PRINTER_OPEN_MAX_ATTEMPTS 3U
#define PRINTER_OPEN_RETRY_MS     50U

static PrinterErr_t open(Printer* dev) {
    (void)dev;

    LOG_PRNT("Printer T3Rtos: open requested, isOpen=%d", (int)isOpen);

    if (isOpen) {
        LOG_PRNT("Printer T3Rtos: already open; skipping DDI open");
        return PRNT_ERR_OK;
    }

    PrinterErr_t err = PRNT_ERR_NOK;

    for (uint8_t attempt = 1; attempt <= PRINTER_OPEN_MAX_ATTEMPTS; attempt++) {

        LOG_PRNT("Printer T3Rtos: opening device, attempt=%u/%u",
                 (unsigned int)attempt,
                 (unsigned int)PRINTER_OPEN_MAX_ATTEMPTS);

        s32 ret = ddi_thmprn_open();

        err = translateDdiErr(ret);

        if (err == PRNT_ERR_OK) {
            isOpen = true;

            LOG_PRNT("Printer T3Rtos: device opened successfully");

            return PRNT_ERR_OK;
        }

        LOG_PRNT("Printer T3Rtos: open failed; ddi=%ld, err=%d", (long)ret,
                 (int)err);

        ddi_thmprn_close();

        if (attempt < PRINTER_OPEN_MAX_ATTEMPTS) {
            sdkSysSleep(PRINTER_OPEN_RETRY_MS);
        }
    }

    LOG_PRNT("Printer T3Rtos: all open attempts failed, err=%d", (int)err);

    return err;
}

static PrinterErr_t close(Printer* dev) {
    (void)dev;

    LOG_PRNT("Printer T3Rtos: close requested, isOpen=%d", (int)isOpen);

    if (!isOpen) {
        LOG_PRNT("Printer T3Rtos: already closed; skipping DDI close");
        return PRNT_ERR_OK;
    }

    LOG_PRNT("Printer T3Rtos: calling ddi_thmprn_close");

    s32          ret = ddi_thmprn_close();
    PrinterErr_t err = translateDdiErr(ret);

    if (err != PRNT_ERR_OK) {
        LOG_PRNT("Printer T3Rtos: close failed; ddi=%ld, err=%d", (long)ret,
                 (int)err);

        return err;
    }

    isOpen = false;

    LOG_PRNT("Printer T3Rtos: device closed successfully");

    return PRNT_ERR_OK;
}

/******************************************************************
 *                      Printer status
 ******************************************************************/

static PrinterStatus_t getStatus(Printer* dev, bool closeDev) {
    LOG_PRNT("Printer T3Rtos: status requested, isOpen=%d", (int)isOpen);

    bool temporaryOpen = !isOpen;

    /*
     * Open temporarily only if the device is not already open.
     * Never interrupt an existing printer session.
     */
    if (temporaryOpen) {
        LOG_PRNT("Printer T3Rtos: temporarily opening for status check");

        PrinterErr_t err = open(dev);

        if (err != PRNT_ERR_OK) {
            LOG_PRNT("Printer T3Rtos: status check failed; "
                     "temporary open error=%d",
                     (int)err);

            return PRNT_STAT_OTHER;
        }
    }

    s32 ret = ddi_thmprn_get_status();

    PrinterStatus_t status = translateDdiStatus(ret);

    LOG_PRNT("Printer T3Rtos: status received; ddi=%ld, status=%d", (long)ret,
             (int)status);

    /*
     * Restore the original device state.
     */
    if (temporaryOpen && closeDev) {
        LOG_PRNT("Printer T3Rtos: closing temporary printer session");

        PrinterErr_t err = close(dev);

        if (err != PRNT_ERR_OK) {
            LOG_PRNT("Printer T3Rtos: temporary close failed, err=%d",
                     (int)err);

            return PRNT_STAT_OTHER;
        }
    } else {
        LOG_PRNT("Printer T3Rtos: preserving existing open session");
    }

    LOG_PRNT("Printer T3Rtos: status check completed; "
             "status=%d, isOpen=%d",
             (int)status, (int)isOpen);

    return status;
}

/******************************************************************
 *                      Print completion
 ******************************************************************/

static PrinterErr_t waitDone(Printer* dev, uint32_t timeoutMs) {
    (void)dev;

    LOG_PRNT("Printer T3Rtos: waiting for completion; "
             "timeout=%lu ms, isOpen=%d",
             (unsigned long)timeoutMs, (int)isOpen);

    uint32_t elapsed        = 0;
    bool     printingLogged = false;

    while (true) {
        s32 status = ddi_thmprn_get_status();

        switch (status) {
        case PRN_FREE:
            LOG_PRNT("Printer T3Rtos: printer ready; "
                     "waited=%lu ms",
                     (unsigned long)elapsed);

            return PRNT_ERR_OK;

        case PRN_PRINTING:
            /*
             * Log only once to avoid flooding the trace output
             * during polling.
             */
            if (!printingLogged) {
                LOG_PRNT("Printer T3Rtos: printing in progress");
                printingLogged = true;
            }
            break;

        case PRN_NO_PAPER:
            LOG_PRNT("Printer T3Rtos: printing failed; "
                     "no paper, waited=%lu ms",
                     (unsigned long)elapsed);

            return PRNT_ERR_NO_PAPER;

        case PRN_OVER_TEMP:
            LOG_PRNT("Printer T3Rtos: printing failed; "
                     "overheated, waited=%lu ms",
                     (unsigned long)elapsed);

            return PRNT_ERR_OVER_HEAT;

        case PRN_PRINTERERR:
            LOG_PRNT("Printer T3Rtos: hardware printer error; "
                     "waited=%lu ms",
                     (unsigned long)elapsed);

            return PRNT_ERR_NOK;

        default:
            if (status < 0) {
                PrinterErr_t err = translateDdiErr(status);

                LOG_PRNT("Printer T3Rtos: status query failed; "
                         "ddi=%ld, err=%d, waited=%lu ms",
                         (long)status, (int)err, (unsigned long)elapsed);

                return err;
            }

            LOG_PRNT("Printer T3Rtos: unexpected printer status=%ld",
                     (long)status);

            return PRNT_ERR_NOK;
        }

        if (elapsed >= timeoutMs) {
            LOG_PRNT("Printer T3Rtos: printing timeout; "
                     "waited=%lu ms, status=%ld",
                     (unsigned long)elapsed, (long)status);

            return PRNT_ERR_TIME_OUT;
        }

        uint32_t delay = timeoutMs - elapsed;

        if (delay > PRINTER_POLL_INTERVAL_MS) {
            delay = PRINTER_POLL_INTERVAL_MS;
        }

        sdkSysSleep(delay);
        elapsed += delay;
    }
}

static PrinterErr_t testRawPrinter(Printer* dev) {
#define TEST_WIDTH  384
#define TEST_HEIGHT 160
#define TEST_STRIDE (TEST_WIDTH / 8)

    uint8_t* bitmap = MEM_ALLOC(TEST_STRIDE * TEST_HEIGHT);
    if (!bitmap) {
        return PRNT_ERR_NOK;
    }

    // Assumes native printer polarity:
    // 0 = white paper, 1 = black dot.
    memset(bitmap, 0x01, TEST_STRIDE * TEST_HEIGHT);

    for (int y = 10; y < TEST_HEIGHT - 10; y += 10) {
        memset(bitmap + y * TEST_STRIDE, 0x00, TEST_STRIDE);
    }

    // Direct SDK call.
    s32 ret = ddi_thmprn_print_image(0, TEST_WIDTH, TEST_HEIGHT, bitmap);

    PrinterErr_t err = translateDdiErr(ret);

    if (err != PRNT_ERR_OK)
        return err;

    err = waitDone(dev, 10000U);
    MEM_FREE(bitmap);
    return err;
}

/******************************************************************
 *                      Gray level management
 ******************************************************************/

static PrinterErr_t setGray(Printer* dev, PrinterGrayLevel_t level) {
    PrinterT3Rtos* self = OOP_CONTAINER_OF(dev, PrinterT3Rtos, base);

    LOG_PRNT("Printer T3Rtos: setGray requested; "
             "current=%d, requested=%d",
             (int)self->grayLevel, (int)level);

    u32 gray;

    switch (level) {
    case PRNT_GRAY_LVL_LOW:
        gray = T3_GRAY_LOW;
        break;

    case PRNT_GRAY_LVL_MEDIUM:
        gray = T3_GRAY_MEDIUM;
        break;

    case PRNT_GRAY_LVL_HIGH:
        gray = T3_GRAY_HIGH;
        break;

    default:
        LOG_PRNT("Printer T3Rtos: invalid gray level=%d", (int)level);

        return PRNT_ERR_INPUT;
    }

    LOG_PRNT("Printer T3Rtos: configuring DDI gray level=%lu",
             (unsigned long)gray);

    s32 ret = ddi_thmprn_ioctl(DDI_THMPRN_CTL_GRAY, gray, 0);

    PrinterErr_t err = translateDdiErr(ret);

    if (err != PRNT_ERR_OK) {
        LOG_PRNT("Printer T3Rtos: setGray failed; ddi=%ld, err=%d", (long)ret,
                 (int)err);

        return err;
    }

    self->grayLevel = level;

    LOG_PRNT("Printer T3Rtos: gray level configured successfully; "
             "level=%d",
             (int)self->grayLevel);

    return PRNT_ERR_OK;
}

static PrinterGrayLevel_t getGray(Printer* dev) {
    PrinterT3Rtos* self = OOP_CONTAINER_OF(dev, PrinterT3Rtos, base);

    LOG_PRNT("Printer T3Rtos: cached gray level=%d", (int)self->grayLevel);

    return self->grayLevel;
}

/******************************************************************
 *                      Bitmap validation
 ******************************************************************/

static PrinterErr_t validateBmp(const uint8_t* bmp, size_t size, uint16_t width,
                                uint16_t height, PrintBg bg) {
    /*
     * Buffer size validation is currently disabled because
     * the public printer interface does not provide its size.
     */
    (void)size;

    if (bmp == NULL) {
        LOG_PRNT("Printer T3Rtos: invalid bitmap; NULL buffer");
        return PRNT_ERR_INPUT;
    }

    if (width == 0 || height == 0) {
        LOG_PRNT("Printer T3Rtos: invalid bitmap dimensions; "
                 "width=%u, height=%u",
                 (unsigned int)width, (unsigned int)height);

        return PRNT_ERR_INPUT;
    }

    if (width > PRINTER_WIDTH_PIX) {
        LOG_PRNT("Printer T3Rtos: bitmap exceeds printer width; "
                 "width=%u, max=%u",
                 (unsigned int)width, (unsigned int)PRINTER_WIDTH_PIX);

        return PRNT_ERR_INPUT;
    }

    if ((width & 7U) != 0U) {
        LOG_PRNT("Printer T3Rtos: bitmap width is not byte-aligned; "
                 "width=%u",
                 (unsigned int)width);

        return PRNT_ERR_INPUT;
    }

    if (bg != PRINT_BG_WHITE && bg != PRINT_BG_BLACK) {
        LOG_PRNT("Printer T3Rtos: invalid bitmap background=%d", (int)bg);

        return PRNT_ERR_INPUT;
    }

    return PRNT_ERR_OK;
}

/******************************************************************
 *                      Bitmap printing
 ******************************************************************/

static PrinterErr_t printBmp(Printer* dev, uint8_t* bmp, uint16_t width,
                             uint16_t height, PrintBg bg) {
    (void)dev;

    LOG_PRNT("Printer T3Rtos: printBmp requested; "
             "width=%u, height=%u, bg=%d, isOpen=%d",
             (unsigned int)width, (unsigned int)height, (int)bg, (int)isOpen);

    PrinterErr_t err = validateBmp(bmp, 0, width, height, bg);

    if (err != PRNT_ERR_OK) {
        LOG_PRNT("Printer T3Rtos: bitmap validation failed, err=%d", (int)err);

        return err;
    }

    size_t size = (size_t)(width >> 3) * height;

    LOG_PRNT("Printer T3Rtos: bitmap validated; size=%lu bytes",
             (unsigned long)size);

    uint32_t tick = GET_TICK();

    if (bg == PRINT_BG_WHITE) {
        LOG_PRNT("Printer T3Rtos: inverting bitmap; size=%lu bytes",
                 (unsigned long)size);

        for (size_t i = 0; i < size; i++) {
            bmp[i] = (uint8_t)~bmp[i];
        }

        LOG_PRNT("Printer T3Rtos: bitmap inversion completed");
    }

    LOG_DEBUG("T3Rtos Printer: recoloring elapsed time = %lu (ms) - tick = %lu "
              "GET_TICK() = %lu",
              GET_TICK() - tick, tick, GET_TICK());

    LOG_PRNT("Printer T3Rtos: calling ddi_thmprn_print_image");

    s32 ret = ddi_thmprn_print_image(0, width, height, bmp);

    LOG_DEBUG("T3Rtos Printer: print elapsed time = %lu (ms) - tick = %lu "
              "GET_TICK() = %lu",
              GET_TICK() - tick, tick, GET_TICK());

    err = translateDdiErr(ret);

    LOG_PRNT("Printer T3Rtos: print image returned; ddi=%ld, err=%d", (long)ret,
             (int)err);

    if (err == PRNT_ERR_NOK) {
        LOG_PRNT("Printer T3Rtos: checking hardware status "
                 "to identify print failure");

        s32 status = ddi_thmprn_get_status();

        LOG_PRNT("Printer T3Rtos: hardware status after failure=%ld",
                 (long)status);

        switch (status) {
        case PRN_NO_PAPER:
            err = PRNT_ERR_NO_PAPER;
            break;

        case PRN_OVER_TEMP:
            err = PRNT_ERR_OVER_HEAT;
            break;

        default:
            break;
        }
    }

    waitDone(dev, 10000U);

    if (err != PRNT_ERR_OK) {
        LOG_PRNT("Printer T3Rtos: bitmap submission failed, err=%d", (int)err);

        return err;
    }

    LOG_PRNT("Printer T3Rtos: bitmap submitted successfully");

    return PRNT_ERR_OK;
}

/******************************************************************
 *                      Constructor
 ******************************************************************/

OOP_CTOR(PrinterT3Rtos) {
    LOG_PRNT("Printer T3Rtos: constructing driver instance");

    self->base.vtable.drvInit   = drvInit;
    self->base.vtable.open      = open;
    self->base.vtable.close     = close;
    self->base.vtable.waitDone  = waitDone;
    self->base.vtable.getStatus = getStatus;
    self->base.vtable.setGray   = setGray;
    self->base.vtable.getGray   = getGray;
    self->base.vtable.printBmp  = printBmp;
    self->base.vtable.rawPrint  = testRawPrinter;

    self->grayLevel = PRNT_GRAY_LVL_LOW;

    LOG_PRNT("Printer T3Rtos: driver construction completed; "
             "default gray=%d",
             (int)self->grayLevel);
}

#endif