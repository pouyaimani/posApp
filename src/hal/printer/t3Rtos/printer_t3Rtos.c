#ifdef DEVICE_TRENDITT3RTOS

#include "printer_t3Rtos.h"
#include "posplatform.h"
#include "sdkPrint.h"
#include "logger.h"
#include "lvgl.h"

static u8* gBuf = NULL;

u32 drawFunc(void* arg) {
    PRINT_DATA* data = (PRINT_DATA*)arg;
    data->buf        = gBuf;
    return DRAW_DATA_FULL;
}

PrinterStatus_t translateSdkStatus(PRINTER_TASK_STATUS st) {
    PrinterStatus_t status;
    switch (st) {
    case SDK_PRINT_FREE:
        status = PRNT_STAT_READY;
        break;
    case SDK_PRINT_PRINTING:
        status = PRNT_STAT_BUSY;
        break;
    case SDK_PRINT_NO_PAPER:
        status = PRNT_STAT_NO_PAPER;
        break;
    case SDK_PRINT_OVER_TEMP:
        status = PRNT_STAT_OVER_HEAT;
        break;
    default:
        status = PRNT_STAT_OTHER;
        break;
    }
    return status;
}

PrinterErr_t translateSdkErr(int err) {
    PrinterErr_t error = PRNT_ERR_NOK;
    switch (err) {
    case SDK_PRINT_OK:
        error = PRNT_ERR_OK;
        break;
    case SDK_PRINT_ERR_INPUT:
        error = PRNT_ERR_INPUT;
        break;
    case SDK_PRINT_ERR_TIMEOUT:
        error = PRNT_ERR_TIME_OUT;
        break;
    case SDK_PRINT_ERR_NO_PAPER:
        error = PRNT_ERR_NO_PAPER;
        break;
    case SDK_PRINT_ERR_OVER_HEAT:
        error = PRNT_ERR_OVER_HEAT;
        break;
    default:
        break;
    }
    return error;
}

static void init(Printer* dev) { sdkPrintSetDrawFunc(drawFunc); }

static PrinterErr_t open(Printer* dev) {
    int ret = ddi_thmprn_open();
    if (ret != DDI_OK) {
        return translateSdkErr(SDK_PRINT_ERR_BASE);
    }
    return translateSdkErr(PRNT_ERR_OK);
}

static s32 waitPrinterDone(void) {
    s32 ret;

    while (1) {
        ret = ddi_thmprn_get_status();
        if (ret == PRN_FREE) {
            return DDI_OK;
        }
        if (ret == PRN_NO_PAPER || ret == PRN_OVER_TEMP ||
            ret == PRN_PRINTERERR) {
            return ret;
        }
        sdkSysSleep(10);
    }
}

static PrinterErr_t close(Printer* dev) {
    waitPrinterDone();
    ddi_thmprn_close();
    return translateSdkErr(PRNT_ERR_OK);
}

static PrinterStatus_t getStatus(Printer* priter) {
    return translateSdkStatus(sdkPrintGetStatus());
}

static PrinterErr_t setGray(Printer* priter, PrinterGrayLevel_t level) {
    PRINTER_GRAY_LEVEL lv = SDK_PRINT_GRAY_M;
    if (level == PRNT_GRAY_LVL_LOW) {
        lv = SDK_PRINT_GRAY_L;
    } else if (level == PRNT_GRAY_LVL_HIGH) {
        lv = SDK_PRINT_GRAY_H;
    }
    ddi_thmprn_ioctl(DDI_THMPRN_CTL_GRAY, 1, 0);
    return translateSdkErr(PRNT_ERR_OK);
}

static PrinterGrayLevel_t getGray(Printer* printer) {
    switch (sdkPrintGetGray()) {
    case SDK_PRINT_GRAY_L:
        return PRNT_GRAY_LVL_LOW;

    case SDK_PRINT_GRAY_M:
        return PRNT_GRAY_LVL_MEDIUM;

    case SDK_PRINT_GRAY_H:
        return PRNT_GRAY_LVL_HIGH;

    default:
        return PRNT_GRAY_LVL_MEDIUM;
    }
}

static PrinterErr_t printBmp(Printer* priter, uint8_t* bmp, uint16_t width,
                             uint16_t height, PrintBg bg) {
    PrintFormat format = {0};
    gBuf               = bmp;
    if (bg == PRINT_BG_WHITE) {
        for (size_t i = 0; i < (width >> 3) * height; i++) {
            gBuf[i] = ~gBuf[i];
        }
    }
    // int ret = sdkPrintImage(&format, (const u8*)gBuf, width, height);
    // ret     = sdkPrintStart();
    int ret = ddi_thmprn_print_image(0, width, height, gBuf);
    if (ret != DDI_OK) {
        return translateSdkErr(SDK_PRINT_ERR_BASE);
    }
    return translateSdkErr(PRNT_ERR_OK);
}

OOP_CTOR(PrinterT3Rtos) {
    self->base.vtable.init      = init;
    self->base.vtable.open      = open;
    self->base.vtable.close     = close;
    self->base.vtable.getStatus = getStatus;
    self->base.vtable.setGray   = setGray;
    self->base.vtable.getGray   = getGray;
    self->base.vtable.printBmp  = printBmp;
}

#endif