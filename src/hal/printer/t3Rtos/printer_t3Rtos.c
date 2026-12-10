#ifdef DEVICE_TRENDITT3RTOS

#include "printer_t3Rtos.h"
#include "posplatform.h"
#include "sdkPrint.h"
#include "logger.h"
#include "lvgl.h"

#define T3_GRAY_LOW    0U
#define T3_GRAY_MEDIUM 1U
#define T3_GRAY_HIGH   2U

#define PRINTER_POLL_INTERVAL_MS 10U

static bool isOpen = false;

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
    default:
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
        LOG_TRACE("Printer: DDI error = %ld", (long)ret);
        return PRNT_ERR_NOK;
    }
}

static PrinterErr_t drvInit(Printer* dev) {
    (void)dev;
    return PRNT_ERR_OK;
}

static PrinterErr_t open(Printer* dev) {
    (void)dev;
    if (isOpen) {
        return PRNT_ERR_OK;
    }
    PrinterErr_t err = translateDdiErr(ddi_thmprn_open());
    if (err == PRNT_ERR_OK) {
        isOpen = true;
    }
    return err;
}

static PrinterErr_t waitDone(Printer* dev, uint32_t timeoutMs) {
    (void)dev;

    uint32_t elapsed = 0;

    while (true) {
        s32 status = ddi_thmprn_get_status();

        switch (status) {
        case PRN_FREE:
            return PRNT_ERR_OK;

        case PRN_PRINTING:
            break;

        case PRN_NO_PAPER:
            return PRNT_ERR_NO_PAPER;

        case PRN_OVER_TEMP:
            return PRNT_ERR_OVER_HEAT;

        case PRN_PRINTERERR:
            return PRNT_ERR_NOK;

        default:
            if (status < 0) {
                return translateDdiErr(status);
            }

            return PRNT_ERR_NOK;
        }

        if (elapsed >= timeoutMs) {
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

static PrinterErr_t close(Printer* dev) {
    (void)dev;
    // waitDone();
    PrinterErr_t err = translateDdiErr(ddi_thmprn_close());
    if (err == PRNT_ERR_OK) {
        isOpen = false;
    }
    return err;
}

static PrinterStatus_t getStatus(Printer* dev) {
    (void)dev;
    close(dev);
    PrinterErr_t err = open(dev);
    if (err != PRNT_ERR_OK) {
        LOG_TRACE("Printer: dev opening failed. error = %d", err);
        return PRNT_STAT_OTHER;
    }
    return translateDdiStatus(ddi_thmprn_get_status());
}

static PrinterErr_t setGray(Printer* dev, PrinterGrayLevel_t level) {
    PrinterT3Rtos* self = OOP_CONTAINER_OF(dev, PrinterT3Rtos, base);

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
        return PRNT_ERR_INPUT;
    }

    PrinterErr_t err =
        translateDdiErr(ddi_thmprn_ioctl(DDI_THMPRN_CTL_GRAY, gray, 0));

    if (err == PRNT_ERR_OK) {
        self->grayLevel = level;
    }

    return err;
}

static PrinterGrayLevel_t getGray(Printer* dev) {
    PrinterT3Rtos* self = OOP_CONTAINER_OF(dev, PrinterT3Rtos, base);

    return self->grayLevel;
}

static PrinterErr_t validateBmp(const uint8_t* bmp, size_t size, uint16_t width,
                                uint16_t height, PrintBg bg) {
    if (bmp == NULL || width == 0 || height == 0) {
        return PRNT_ERR_INPUT;
    }

    if (width > PRINTER_WIDTH_PIX) {
        return PRNT_ERR_INPUT;
    }

    if ((width & 7U) != 0U) {
        return PRNT_ERR_INPUT;
    }

    if (bg != PRINT_BG_WHITE && bg != PRINT_BG_BLACK) {
        return PRNT_ERR_INPUT;
    }

    size_t required = ((size_t)width / 8U) * height;

    if (size < required) {
        return PRNT_ERR_INPUT;
    }

    // if (required > T3_PRINTER_BUF_SIZE) {
    //     return PRNT_ERR_INPUT;
    // }

    return PRNT_ERR_OK;
}

static PrinterErr_t printBmp(Printer* dev, uint8_t* bmp, uint16_t width,
                             uint16_t height, PrintBg bg) {
    (void)dev;

    PrinterErr_t err = validateBmp(bmp, 0, width, height, bg);

    if (err != PRNT_ERR_OK) {
        return err;
    }

    if (bg == PRINT_BG_WHITE) {
        size_t size = (size_t)(width >> 3) * height;

        for (size_t i = 0; i < size; i++) {
            bmp[i] = ~bmp[i];
        }
    }

    s32 ret = ddi_thmprn_print_image(0, width, height, bmp);

    err = translateDdiErr(ret);

    if (err == PRNT_ERR_NOK) {
        s32 status = ddi_thmprn_get_status();

        switch (status) {
        case PRN_NO_PAPER:
            return PRNT_ERR_NO_PAPER;

        case PRN_OVER_TEMP:
            return PRNT_ERR_OVER_HEAT;

        default:
            break;
        }
    }

    return err;
}

OOP_CTOR(PrinterT3Rtos) {
    self->base.vtable.drvInit   = drvInit;
    self->base.vtable.open      = open;
    self->base.vtable.close     = close;
    self->base.vtable.waitDone  = waitDone;
    self->base.vtable.getStatus = getStatus;
    self->base.vtable.setGray   = setGray;
    self->base.vtable.getGray   = getGray;
    self->base.vtable.printBmp  = printBmp;

    self->grayLevel = PRNT_GRAY_LVL_LOW;
}

#endif