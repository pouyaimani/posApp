#ifdef DEVICE_TRENDITT3RTOS

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include "printer_t3Rtos.h"
#include "posplatform.h"
#include "sdkPrint.h"
#include "logger.h"
#include "lvgl.h"
#include "sys/sys.h"

#define T3_OPEN_ATTEMPTS 3U
#define T3_RETRY_MS      50U
#define T3_POLL_MS       10U
#define T3_TIMEOUT_MS    10000U

/* Single printer, serialized callers. The SDK owns the print queue.
 * Keep borrowed bitmap storage alive until waitDone or close succeeds
 * if a print times out or the session cannot be closed.
 */
static struct {
    bool        open;
    bool        graySet;
    bool        submitted;
    PrintFormat format;
    uint8_t*    bitmap;
    size_t      invertedBytes;
    bool        ownsBitmap;
} session;

/* Set to 0 at build time to disable detailed tracing. Never log pixel data. */
#ifndef T3_PRINT_TRACE
#define T3_PRINT_TRACE 1
#endif

#if T3_PRINT_TRACE
static unsigned long traceSequence;
static unsigned long traceJob;
static uint32_t      traceStart;
#define T3_TRACE(...) LOG_PRNT("T3 " __VA_ARGS__)
#else
#define T3_TRACE(...) ((void)0)
#endif

static void beginTrace(void) {
#if T3_PRINT_TRACE
    traceJob   = ++traceSequence;
    traceStart = (uint32_t)GET_TICK();
#endif
}

static void traceStep(const char* step, long result) {
#if T3_PRINT_TRACE
    T3_TRACE("job=%lu elapsed_ms=%lu %s result=%ld", traceJob,
             (unsigned long)((uint32_t)GET_TICK() - traceStart), step, result);
#endif
    (void)step;
    (void)result;
}

static PrinterErr_t sdkError(int32_t rc) {
    switch (rc) {
    case SDK_PRINT_OK:
        return PRNT_ERR_OK;
    case SDK_PRINT_ERR_INPUT:
        return PRNT_ERR_INPUT;
    case SDK_PRINT_ERR_TIMEOUT:
        return PRNT_ERR_TIME_OUT;
    case SDK_PRINT_ERR_NO_PAPER:
        return PRNT_ERR_NO_PAPER;
    case SDK_PRINT_ERR_OVER_HEAT:
        return PRNT_ERR_OVER_HEAT;
    default:
        return PRNT_ERR_NOK;
    }
}

static PrinterStatus_t sdkStatus(void) {
    PRINTER_TASK_STATUS raw = sdkPrintGetStatus();
#if T3_PRINT_TRACE
    static int previous = -1;
    if ((int)raw != previous) {
        previous = (int)raw;
        T3_TRACE("sdkPrintGetStatus changed to %d", previous);
    }
#endif
    switch (raw) {
    case SDK_PRINT_FREE:
        return PRNT_STAT_READY;
    case SDK_PRINT_PRINTING:
        return PRNT_STAT_BUSY;
    case SDK_PRINT_NO_PAPER:
        return PRNT_STAT_NO_PAPER;
    case SDK_PRINT_OVER_TEMP:
        return PRNT_STAT_OVER_HEAT;
    default:
        return PRNT_STAT_OTHER;
    }
}

static PrinterErr_t statusError(PrinterStatus_t st) {
    switch (st) {
    case PRNT_STAT_READY:
        return PRNT_ERR_OK;
    case PRNT_STAT_BUSY:
        return PRNT_ERR_BUSY;
    case PRNT_STAT_NO_PAPER:
        return PRNT_ERR_NO_PAPER;
    case PRNT_STAT_OVER_HEAT:
        return PRNT_ERR_OVER_HEAT;
    default:
        return PRNT_ERR_NOK;
    }
}

static u32 testDrawCallback(void* arg) {
    PRINT_DATA* data = (PRINT_DATA*)arg;

    LOG_PRNT("T3 TEST: draw callback entered");

    if (!data || !data->node) {
        LOG_PRNT("T3 TEST: invalid draw data");
        return DRAW_DATA_ERROR;
    }

    LOG_PRNT("T3 TEST: type=%u, width=%lu, height=%lu, "
             "offset=%lu, renderFlag=%d",
             (unsigned int)data->node->type, (unsigned long)data->node->width,
             (unsigned long)data->node->height, (unsigned long)data->offset,
             (int)data->renderFlag);

    // Diagnostic only. No rendering implemented yet.
    return DRAW_DATA_ERROR;
}

static void invertBytes(uint8_t* p, size_t n) {
    for (size_t i = 0; i < n; ++i)
        p[i] = (uint8_t)~p[i];
}

/* Match the void drvInit slot in printer.h. Opening initializes the SDK. */
static void t3Init(Printer* dev) {
    (void)dev;
    T3_TRACE("drvInit open=%d", (int)session.open);
}

static PrinterErr_t t3Open(Printer* dev) {
    if (!dev)
        return PRNT_ERR_INPUT;
    if (session.open) {
        T3_TRACE("open skipped, already open");
        return PRNT_ERR_OK;
    }

    int32_t rc = SDK_PRINT_ERR_BASE;
    for (unsigned attempt = 1; attempt <= T3_OPEN_ATTEMPTS; ++attempt) {
        T3_TRACE("sdkPrintOpen attempt=%u/%u", attempt, T3_OPEN_ATTEMPTS);
        rc = sdkPrintOpen();
        T3_TRACE("sdkPrintOpen rc=%ld err=%d", (long)rc, (int)sdkError(rc));
        if (rc == SDK_PRINT_OK) {
            session.open = true;
            return PRNT_ERR_OK;
        }
        LOG_PRNT("T3 sdkPrintOpen attempt=%u rc=%ld", attempt, (long)rc);
        if (attempt < T3_OPEN_ATTEMPTS) {
            T3_TRACE("retry delay_ms=%u", T3_RETRY_MS);
            sdkSysSleep(T3_RETRY_MS);
        }
    }
    return sdkError(rc);
}

/* Only called when the device is no longer printing. */
static PrinterErr_t closeIdle(void) {
    if (session.submitted) {
        traceStep("sdkPrintClear begin", 0);
        sdkPrintClear();
    }
    T3_TRACE("sdkPrintClose submitted=%d", (int)session.submitted);
    int32_t rc = sdkPrintClose();
    if (rc != SDK_PRINT_OK) {
        LOG_PRNT("T3 sdkPrintClose rc=%ld", (long)rc);
        return sdkError(rc);
    }
    T3_TRACE("sdkPrintClose OK restore_bytes=%lu free_diagnostic=%d",
             (unsigned long)session.invertedBytes, (int)session.ownsBitmap);
    session.open = false;
    if (session.submitted)
        traceStep("session closed", 0);
    session.submitted = false;
    invertBytes(session.bitmap, session.invertedBytes);
    if (session.ownsBitmap && session.bitmap) {
        MEM_FREE(session.bitmap);
    }
    session.bitmap        = NULL;
    session.invertedBytes = 0;
    session.ownsBitmap    = false;
    return PRNT_ERR_OK;
}

static PrinterErr_t t3Close(Printer* dev) {
    if (!dev)
        return PRNT_ERR_INPUT;
    if (!session.open)
        return PRNT_ERR_OK;
    if (sdkStatus() == PRNT_STAT_BUSY) {
        T3_TRACE("close deferred, printer busy");
        return PRNT_ERR_BUSY;
    }
    return closeIdle();
}

static PrinterStatus_t t3Status(Printer* dev, bool closeDev) {
    bool temporary = !session.open;
    if (t3Open(dev) != PRNT_ERR_OK)
        return PRNT_STAT_OTHER;
    PrinterStatus_t st = sdkStatus();
    T3_TRACE("getStatus temporary=%d closeDev=%d status=%d", (int)temporary,
             (int)closeDev, (int)st);
    if (temporary && closeDev && st != PRNT_STAT_BUSY &&
        closeIdle() != PRNT_ERR_OK)
        return PRNT_STAT_OTHER;
    return st;
}

static PrinterErr_t t3Wait(Printer* dev, uint32_t timeoutMs) {
    if (!dev)
        return PRNT_ERR_INPUT;
    if (!session.open)
        return PRNT_ERR_OK;

    T3_TRACE("waitDone timeout_ms=%lu poll_ms=%u", (unsigned long)timeoutMs,
             T3_POLL_MS);
    unsigned polls = 0;
    for (;;) {
        ++polls;
        PrinterErr_t err = statusError(sdkStatus());
        if (err != PRNT_ERR_BUSY) {
            T3_TRACE("waitDone polls=%u status_err=%d", polls, (int)err);
            if (session.submitted)
                traceStep("waitDone", (long)err);
            if (session.submitted) {
                PrinterErr_t end = closeIdle();
                if (err == PRNT_ERR_OK)
                    return end;
            }
            return err;
        }
        if (!timeoutMs) {
            LOG_PRNT("T3 wait timeout polls=%u pending=%d", polls,
                     (int)session.submitted);
            return PRNT_ERR_TIME_OUT;
        }
        if (polls == 1 || polls % 100U == 0)
            T3_TRACE("busy polls=%u remaining_ms=%lu", polls,
                     (unsigned long)timeoutMs);
        uint32_t delay = timeoutMs < T3_POLL_MS ? timeoutMs : T3_POLL_MS;
        sdkSysSleep(delay);
        timeoutMs -= delay;
    }
}

static PrinterErr_t t3SetGray(Printer* dev, PrinterGrayLevel_t level) {
    PRINTER_GRAY_LEVEL gray;
    switch (level) {
    case PRNT_GRAY_LVL_LOW:
        gray = SDK_PRINT_GRAY_L;
        break;
    case PRNT_GRAY_LVL_MEDIUM:
        gray = SDK_PRINT_GRAY_M;
        break;
    case PRNT_GRAY_LVL_HIGH:
        gray = SDK_PRINT_GRAY_H;
        break;
    default:
        return PRNT_ERR_INPUT;
    }
    if (session.submitted) {
        T3_TRACE("operation blocked by pending image");
        return PRNT_ERR_BUSY;
    }
    PrinterErr_t err = t3Open(dev);
    if (err != PRNT_ERR_OK)
        return err;
    int32_t rc = sdkPrintSetGray(gray);
    err        = sdkError(rc);
    T3_TRACE("sdkPrintSetGray level=%d sdk=%d rc=%ld err=%d", (int)level,
             (int)gray, (long)rc, (int)err);
    if (err == PRNT_ERR_OK) {
        PrinterT3Rtos* self = OOP_CONTAINER_OF(dev, PrinterT3Rtos, base);
        self->grayLevel     = level;
        session.graySet     = true;
    }
    return err;
}

static PrinterGrayLevel_t t3GetGray(Printer* dev) {
    if (!dev)
        return PRNT_GRAY_LVL_LOW;
    PrinterT3Rtos* self = OOP_CONTAINER_OF(dev, PrinterT3Rtos, base);
    if (session.open && !session.submitted) {
        PRINTER_GRAY_LEVEL actual = sdkPrintGetGray();
        T3_TRACE("sdkPrintGetGray sdk=%d cached=%d", (int)actual,
                 (int)self->grayLevel);
        switch (actual) {
        case SDK_PRINT_GRAY_L:
            return PRNT_GRAY_LVL_LOW;
        case SDK_PRINT_GRAY_M:
            return PRNT_GRAY_LVL_MEDIUM;
        case SDK_PRINT_GRAY_H:
            return PRNT_GRAY_LVL_HIGH;
        default:
            break;
        }
    }
    T3_TRACE("getGray cached=%d", (int)self->grayLevel);
    return self->grayLevel;
}

static PrinterErr_t prepareJob(Printer* dev) {
    if (session.submitted) {
        T3_TRACE("operation blocked by pending image");
        return PRNT_ERR_BUSY;
    }
    PrinterErr_t err    = t3Open(dev);
    int32_t      drawRc = sdkPrintSetDrawFunc(testDrawCallback);

    LOG_PRNT("T3 TEST: sdkPrintSetDrawFunc rc=%ld", (long)drawRc);
    if (err != PRNT_ERR_OK)
        return err;
    err = statusError(sdkStatus());
    if (err != PRNT_ERR_OK)
        return err;
    if (session.graySet) {
        PrinterT3Rtos* self = OOP_CONTAINER_OF(dev, PrinterT3Rtos, base);
        if (t3GetGray(dev) != self->grayLevel)
            return t3SetGray(dev, self->grayLevel);
    }
    return PRNT_ERR_OK;
}

/* Legacy image convention: tightly packed monochrome rows without the
 * LVGL palette. No extra image buffer or manual splitting for receipts.
 * Only the standalone diagnostic owns its bitmap. */
static PrinterErr_t submitImage(Printer* dev, uint8_t* bmp, uint16_t width,
                                uint16_t height, PrintBg bg, bool owned) {
    beginTrace();
    traceStep("submit begin", 0);
    T3_TRACE("width=%u height=%u stride=%u bytes=%lu bg=%d diagnostic=%d",
             (unsigned)width, (unsigned)height, (unsigned)(width / 8U),
             (unsigned long)(width / 8U) * height, (int)bg, (int)owned);
    session.bitmap     = bmp;
    session.ownsBitmap = owned;
    session.invertedBytes =
        (bg == PRINT_BG_WHITE) ? (size_t)(width / 8U) * height : 0U;
    invertBytes(bmp, session.invertedBytes);
    traceStep("inverted bytes", (long)session.invertedBytes);
    memset(&session.format, 0, sizeof(session.format));
    session.submitted = true;

    int32_t rc = sdkPrintImage(&session.format, bmp, width, height);
    traceStep("sdkPrintImage", (long)rc);
    if (rc == SDK_PRINT_OK) {
        rc = sdkPrintStart();
        traceStep("sdkPrintStart", (long)rc);
        if (rc != SDK_PRINT_OK)
            LOG_PRNT("T3 sdkPrintStart rc=%ld", (long)rc);
    } else {
        LOG_PRNT("T3 sdkPrintImage rc=%ld", (long)rc);
    }

    if (rc != SDK_PRINT_OK) {
        PrinterErr_t    err = sdkError(rc);
        PrinterStatus_t st  = sdkStatus();
        if (st != PRNT_STAT_BUSY) {
            if (err == PRNT_ERR_NOK && st != PRNT_STAT_READY)
                err = statusError(st);
            (void)closeIdle();
        } else {
            (void)t3Wait(dev, T3_TIMEOUT_MS);
        }
        traceStep("submit failed", (long)err);
        return err;
    }
    PrinterErr_t err = t3Wait(dev, T3_TIMEOUT_MS);
    traceStep("submit end", (long)err);
    if (err != PRNT_ERR_OK)
        LOG_PRNT("T3 print completion failed err=%d", (int)err);
    return err;
}

static PrinterErr_t printBmp(Printer* dev, uint8_t* bmp, uint16_t width,
                             uint16_t height, PrintBg bg) {
    if (!dev || !bmp || !width || !height || width > PRINTER_WIDTH_PIX ||
        (width & 7U) || (bg != PRINT_BG_WHITE && bg != PRINT_BG_BLACK)) {
        LOG_PRNT("T3 invalid bitmap dev=%d data=%d width=%u height=%u bg=%d",
                 dev != NULL, bmp != NULL, (unsigned)width, (unsigned)height,
                 (int)bg);
        return PRNT_ERR_INPUT;
    }

    PrinterErr_t err = prepareJob(dev);
    if (err != PRNT_ERR_OK) {
        LOG_PRNT("T3 printBmp prepare failed err=%d", (int)err);
        return err;
    }
    return submitImage(dev, bmp, width, height, bg, false);
}

static PrinterErr_t testRawPrinter(Printer* dev) {
    enum { WIDTH = 384, HEIGHT = 160, STRIDE = WIDTH / 8 };
    static const uint8_t thickness[] = {1, 2, 3, 5, 10, 20};
    PrinterErr_t         err         = prepareJob(dev);
    if (err != PRNT_ERR_OK)
        return err;
    uint8_t* bmp = MEM_ALLOC(STRIDE * HEIGHT);
    if (!bmp) {
        LOG_PRNT("T3 diagnostic allocation failed bytes=%u",
                 (unsigned)(STRIDE * HEIGHT));
        return PRNT_ERR_NOK;
    }
    T3_TRACE("rawPrint bands=1,2,3,5,10,20");

    // Native input polarity: zero background, one bits for printed dots.
    memset(bmp, 0x00, STRIDE * HEIGHT);
    unsigned y = 10;
    for (size_t i = 0; i < sizeof(thickness) / sizeof(thickness[0]); ++i) {
        memset(bmp + y * STRIDE, 0xFF, STRIDE * thickness[i]);
        y += thickness[i] + 10U;
    }
    return submitImage(dev, bmp, WIDTH, HEIGHT, PRINT_BG_BLACK, true);
}

OOP_CTOR(PrinterT3Rtos) {
    T3_TRACE("construct SDK driver attempts=%u retry_ms=%u timeout_ms=%u",
             T3_OPEN_ATTEMPTS, T3_RETRY_MS, T3_TIMEOUT_MS);
    self->base.vtable.drvInit   = t3Init;
    self->base.vtable.open      = t3Open;
    self->base.vtable.close     = t3Close;
    self->base.vtable.waitDone  = t3Wait;
    self->base.vtable.getStatus = t3Status;
    self->base.vtable.setGray   = t3SetGray;
    self->base.vtable.getGray   = t3GetGray;
    self->base.vtable.printBmp  = printBmp;
    self->base.vtable.rawPrint  = testRawPrinter;
    self->grayLevel             = PRNT_GRAY_LVL_LOW;
}

#endif
