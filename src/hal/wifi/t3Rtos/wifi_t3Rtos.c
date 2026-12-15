#ifdef DEVICE_TRENDITT3RTOS

#include "wifi_t3Rtos.h"
#include "posplatform.h"
#include "sdkWifi.h"
#include "sys/sys.h"
#include "logger.h"
#include "utility/arith.h"

static WifiAPInfo* apinfo     = NULL;
static WifiAPInfo* selectedAp = NULL;

static void libEncodeSsid(char* src, u32 srcLen) {
    char  temp[128] = {0};
    char* tok       = "\\x";
    int   i = 0, j = 0;

    for (i = 0; i < strlen(src);) {
        if (0 == memcmp(src + i, tok, strlen(tok))) {
            ascToBcd(&temp[j++], src + i + strlen(tok), 2);
            i += 4;
        } else {
            temp[j++] = src[i++];
        }
    }

    memset(src, 0, srcLen);
    memcpy(src, temp, j);

    // strip the ""
    if (src[0] == '"' && src[strlen(src) - 1] == '"') {
        memset(temp, 0, sizeof(temp));
        snprintf(temp, sizeof(temp), "%s", src);

        memset(src, 0, srcLen);
        memcpy(src, temp + 1, strlen(temp) - 2);
    }
}

static void filterEmptySSID(WifiAPInfo* wifiApInfo, u32* num) {
    WifiAPInfo* tempInfo = NULL;
    s32         i = 0, j = 0;
    u32         tempNum = 0;

    if (!wifiApInfo || !num) {
        return;
    }

    tempNum  = *num;
    tempInfo = sdkSysGetMem(sizeof(WifiAPInfo) * tempNum);
    memset(tempInfo, 0, sizeof(WifiAPInfo) * tempNum);

    memcpy(tempInfo, wifiApInfo, sizeof(WifiAPInfo) * tempNum);

    for (i = 0; i < tempNum; i++) {
        LOG_WIFI("before encoding = %s", tempInfo[i].mSsid);
        libEncodeSsid(tempInfo[i].mSsid, sizeof(tempInfo[i].mSsid));
        LOG_WIFI("after encoding = %s", tempInfo[i].mSsid);
        if (strlen(tempInfo[i].mSsid) > 0 && tempInfo[i].mSecMode != 0) {
            memcpy(&wifiApInfo[j], &tempInfo[i], sizeof(WifiAPInfo));
            j++;
        }
    }

    sdkSysFreeMem(tempInfo);
    *num = (u32)(j);
}

static void sortApInfo(WifiAPInfo* apInfo, int num) {
    int               i, j;
    WifiAPInfo        temp          = {0};
    wifi_wpa_status_t currentApInfo = {0};

    for (i = 0; i < num - 1; i++) {
        for (j = 0; j < num - 1 - i; j++) {
            if (apInfo[j].mRssi < apInfo[j + 1].mRssi) {
                memcpy(&temp, &apInfo[j], sizeof(WifiAPInfo));
                memcpy(&apInfo[j], &apInfo[j + 1], sizeof(WifiAPInfo));
                memcpy(&apInfo[j + 1], &temp, sizeof(WifiAPInfo));
            }
        }
    }

    sdkWifiIoctl(WIFI_IOCTL_GETWPASTATUS, (uintptr_t)&currentApInfo, 0);
    // put current connection wifi first
    for (i = 1; i < num; i++) {
        if ((strcmp(apInfo[i].mSsid, currentApInfo.ssid) != 0)) {
            continue;
        }

        memset(&temp, 0x00, sizeof(WifiAPInfo));
        memcpy(&temp, &apInfo[i], sizeof(WifiAPInfo));

        memset(&apInfo[i], 0x00, sizeof(WifiAPInfo));
        memcpy(&apInfo[i], &apInfo[0], sizeof(WifiAPInfo));

        memset(&apInfo[0], 0x00, sizeof(WifiAPInfo));
        memcpy(&apInfo[0], &temp, sizeof(WifiAPInfo));
        break;
    }
}

static WifiErr_t translateSdkErr(int err) {
    WifiErr_t wifiErr;
    switch (err) {
    case SDK_WIFI_OK:
        wifiErr = WIFI_ERR_OK;
        break;
    case SDK_WIFI_ERR_INPUT:
        wifiErr = WIFI_ERR_INPUT;
        break;
    case SDK_WIFI_ERR_TIMEOUT:
        wifiErr = WIFI_ERR_TIME_OUT;
        break;
    default:
        wifiErr = WIFI_ERR_NOK;
        break;
    }
    return wifiErr;
}

static void copyWifiAp(Wifi* wifi, WifiAPInfo* apInfo, uint32_t num) {
    wifi->apList.size = num;
    for (uint32_t i = 0; i < num; i++) {
        LOG_WIFI("wifi ap (%d): %s", i, apInfo[i].mSsid);
        snprintf(wifi->apList.list[i].essid, sizeof(wifi->apList.list[i].essid),
                 "%s", apinfo[i].mSsid);
        snprintf(wifi->apList.list[i].mac, sizeof(wifi->apList.list[i].mac),
                 "%s", apinfo[i].mMac);
        wifi->apList.list[i].secMode = apinfo[i].mSecMode;
        wifi->apList.list[i].idx     = i;
    }
}

static WifiErr_t open(Wifi* wifi) {
    VAR_UNUSED(wifi);
    return translateSdkErr(sdkWifiOpen());
}

static WifiErr_t init(Wifi* wifi) { return open(wifi); }

static void releaseScanBuffer(void) {
    if (apinfo != NULL) {
        MEM_FREE(apinfo);
        apinfo = NULL;
    }
}

static WifiErr_t close(Wifi* wifi) {
    WifiErr_t err = translateSdkErr(sdkWifiClose());

    if (err != WIFI_ERR_OK) {
        return err;
    }

    releaseScanBuffer();

    wifi->scanSt      = WIFI_SCAN_FAILED;
    wifi->apList.size = 0u;

    return WIFI_ERR_OK;
}

static WifiErr_t startScan(Wifi* wifi) {
    LOG_WIFI("WiFi HAL: starting scan");

    if (apinfo != NULL) {
        LOG_ERROR("WiFi HAL: previous scan still owns buffer");
        return WIFI_ERR_NOK;
    }

    wifi->scanSt      = WIFI_SCAN_FAILED;
    wifi->apList.size = 0u;

    apinfo = MEM_ALLOC(sizeof(WifiAPInfo) * LEN_WIFI_AP_LIST);

    if (apinfo == NULL) {
        LOG_ERROR("WiFi HAL: scan buffer allocation failed");
        return WIFI_ERR_NOK;
    }

    WifiErr_t err =
        translateSdkErr(sdkWifiStartScanAP(apinfo, LEN_WIFI_AP_LIST));

    if (err != WIFI_ERR_OK) {
        LOG_ERROR("WiFi HAL: sdkWifiStartScanAP failed=%d", (int)err);
        releaseScanBuffer();
        return err;
    }

    wifi->scanSt = WIFI_SCAN_UNDER_PROCESS;

    LOG_WIFI("WiFi HAL: scan started");

    return WIFI_ERR_OK;
}

static WifiErr_t connect(Wifi* wifi, WifiApInfo_t* ap, char* pass) {
    WifiAPPasswordInfo passInfo;
    memset(passInfo.mWpaPassword, 0, sizeof(passInfo.mWpaPassword));
    snprintf(passInfo.mWpaPassword, sizeof(passInfo.mWpaPassword), "%s", pass);
    WifiAPInfo wap;
    memcpy(wap.mSsid, ap->essid, sizeof(wap.mSsid));
    memcpy(wap.mMac, ap->mac, sizeof(wap.mMac));
    wap.mSecMode  = ap->secMode;
    WifiErr_t err = translateSdkErr(sdkWifiConnectAP(&wap, &passInfo));
    return err;
}

static WifiErr_t disconnect(Wifi* wifi) {
    return translateSdkErr(sdkWifiDisConnectAP());
}

static WifiScanSt_t getScanStatus(Wifi* wifi) {

    if (apinfo == NULL)
        return wifi->scanSt;

    uint32_t apNum = 0u;

    WIFI_SCAN_AP_STATUS st = sdkWifiGetScanAPStatus(&apNum);

    if (st == WIFI_SCAN_AP_ING) {
        wifi->scanSt = WIFI_SCAN_UNDER_PROCESS;
        return wifi->scanSt;
    }

    wifi->scanSt = WIFI_SCAN_FAILED;

    if (st == WIFI_SCAN_AP_SUCCESS && apNum > 0u) {

        if (apinfo == NULL) {
            LOG_ERROR("WiFi HAL: scan complete but buffer is NULL");
            wifi->apList.size = 0u;
            return wifi->scanSt;
        }

        if (apNum > LEN_WIFI_AP_LIST) {
            LOG_WARN("WiFi HAL: AP count exceeds capacity, count=%lu",
                     (unsigned long)apNum);
            apNum = LEN_WIFI_AP_LIST;
        }

        int ret = sdkWifiGetScanApInfos(apinfo, &apNum);

        if (ret == SDK_WIFI_OK) {

            if (apNum > LEN_WIFI_AP_LIST)
                apNum = LEN_WIFI_AP_LIST;

            sortApInfo(apinfo, (int)apNum);
            filterEmptySSID(apinfo, &apNum);
            copyWifiAp(wifi, apinfo, apNum);

            wifi->scanSt = (apNum > 0u) ? WIFI_SCAN_SUCCEED : WIFI_SCAN_FAILED;

            LOG_WIFI("WiFi HAL: scan result=%d, AP count=%lu",
                     (int)wifi->scanSt, (unsigned long)apNum);

        } else {
            LOG_ERROR("WiFi HAL: cannot read scan results, ret=%d", ret);
            wifi->apList.size = 0u;
        }

    } else {
        LOG_WIFI("WiFi HAL: scan unsuccessful, SDK status=%d, AP count=%lu",
                 (int)st, (unsigned long)apNum);
        wifi->apList.size = 0u;
    }

    /* Always release the buffer after the terminal scan result. */
    releaseScanBuffer();

    return wifi->scanSt;
}

static WifiConnectSt_t getConnectStatus(Wifi* wifi) {
    (void)wifi;

    WIFI_CONNECT_AP_STATUS st = sdkWifiGetConnectAPStatus();

    /* Log only when the SDK status changes. */
    static int lastStatus = -1;

    if (lastStatus != (int)st) {
        LOG_WIFI("WiFi SDK: connection status changed %d -> %d", lastStatus,
                 (int)st);

        lastStatus = (int)st;
    }

    switch (st) {
    case WIFI_CONNECT_AP_SUCCESS:
        return WIFI_CONNECT_SUCCEED;

    case WIFI_CONNECT_AP_ERR:
        return WIFI_CONNECT_FAILED;

    default:
        return WIFI_CONNECT_UNDER_PROCESS;
    }
}

static bool isDisconnected(Wifi* wifi) {
    VAR_UNUSED(wifi);

    WIFI_CONNECT_AP_STATUS st = sdkWifiGetConnectAPStatus();

    static int lastStatus = -1;

    if (lastStatus != (int)st) {

        LOG_WIFI("WiFi HAL: disconnect check, SDK status=%d", (int)st);

        lastStatus = (int)st;
    }

    return st == WIFI_CONNECT_AP_ERR;
}

static WifiSigStrength_t getSignalStrength(Wifi* self) {
    if (sdkWifiGetConnectAPStatus() != WIFI_CONNECT_AP_SUCCESS) {
        return WIFI_SIGNAL_DISCONNECT;
    }

    if (selectedAp->mRssi >= -50)
        return WIFI_SIGNAL_STRENGTH_3;
    else if ((selectedAp->mRssi >= -70) && (selectedAp->mRssi < -50))
        return WIFI_SIGNAL_STRENGTH_2;
    else if ((selectedAp->mRssi >= -90) && (selectedAp->mRssi < -70))
        return WIFI_SIGNAL_STRENGTH_1;
    else
        return WIFI_SIGNAL_STRENGTH_0;
}

OOP_CTOR(WifiT3Rtos) {
    self->base.vtable.init              = init;
    self->base.vtable.open              = open;
    self->base.vtable.close             = close;
    self->base.vtable.hstartScan        = startScan;
    self->base.vtable.hconnect          = connect;
    self->base.vtable.hgetScanStatus    = getScanStatus;
    self->base.vtable.hdisconnect       = disconnect;
    self->base.vtable.getConnectStatus  = getConnectStatus;
    self->base.vtable.getSignalStrength = getSignalStrength;
    self->base.vtable.isDisconnected    = isDisconnected;
}

#endif
