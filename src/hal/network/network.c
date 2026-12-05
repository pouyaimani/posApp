#include "network.h"
#include "sys/sys.h"
#include "eventloop.h"
#include "logger.h"
#include "cellular/cellular.h"
#include "wifi/wifi.h"

Network* __network;

#ifdef DEVICE_TRENDITT3RTOS

#include "t3Rtos/network_t3Rtos.h"

static void constructT3Rtos(void) {

    static NetworkT3Rtos obj;

    __network = (Network*)&obj;

    OOP_CALL_CTOR(Network, __network);
    OOP_CALL_CTOR(NetworkT3Rtos, &obj);
}

#endif

/**************** Initialization state ****************/

static NetInitStatus_t initStatus = NET_INIT_IDLE;

static Result_t initResult = {.err = ERR_DSC_OK};

/**************** Operation status ****************/

static bool isInitializing(void) { return initStatus == NET_INIT_PENDING; }

static NetInitStatus_t getInitStatus(void) { return initStatus; }

static Result_t getInitResult(void) { return initResult; }

static bool isCellularBusy(void) {

    return sys()->module.gprs && cellular()->isBusy();
}

static bool isRouteSupported(NetRoute_t route) {

    switch (route) {

    case NET_ROUTE_CELLULAR:
        return sys()->module.gprs;

    case NET_ROUTE_WIFI:
        return sys()->module.wifi;

    default:
        return false;
    }
}

/**************** Route management ****************/

/*
 * Internal route configuration.
 *
 * The caller must own the network operation.
 */
static Result_t applyRoute(NetRoute_t route) {

    Result_t res = {.err = ERR_DSC_OK};

    LOG_TRACE("Network: applying route=%d", (int)route);

    /*
     * sdkNetSetRoute() may internally modify
     * the cellular module state.
     */
    if (sys()->module.gprs) {
        cellular()->invalidateActiveSlot();
    }

    NetError_t err = OOP_CALL(__network, setRoute, route);

    if (err != NET_ERR_OK) {

        LOG_ERROR("Network: setRoute failed, err=%d", (int)err);

        res.err = ERR_DSC_DEVICE;
    }

    return res;
}

/*
 * Public route configuration.
 *
 * Does not initialize the selected module.
 */
static Result_t setRoute(NetRoute_t route) {

    Result_t res = {.err = ERR_DSC_OK};

    if (isInitializing() || isCellularBusy()) {

        LOG_WARN("Network: setRoute rejected, busy");

        res.err = ERR_DSC_DEVICE;
        return res;
    }

    if (!isRouteSupported(route)) {

        LOG_ERROR("Network: unsupported route=%d", (int)route);

        res.err = ERR_DSC_DEVICE;
        return res;
    }

    NetRoute_t currentRoute = OOP_CALL(__network, getRoute);

    if (currentRoute == route) {

        LOG_TRACE("Network: route already configured");

        return res;
    }

    /*
     * Previous initialization status is no longer
     * applicable after changing the route.
     */
    initStatus = NET_INIT_IDLE;

    return applyRoute(route);
}

/**************** Initialization completion ****************/

static void finishInit(Result_t res) {

    initResult = res;

    if (res.err == ERR_DSC_OK) {

        initStatus = NET_INIT_SUCCESS;

        LOG_TRACE("Network: initialization completed");

    } else {

        initStatus = NET_INIT_FAILURE;

        LOG_ERROR("Network: initialization failed, err=%d", (int)res.err);
    }
}

/**************** Cellular initialization checker ****************/

static void checkInitResult(void) {

    if (!isInitializing())
        return;

    CellOpenStatus_t status = cellular()->getOpenStatus();

    Result_t res = {.err = ERR_DSC_OK};

    switch (status) {

    case CELL_OPEN_PENDING:
        return;

    case CELL_OPEN_SUCCESS:

        LOG_TRACE("Network: cellular module opened");

        break;

    case CELL_OPEN_TIMEOUT:

        LOG_ERROR("Network: cellular opening timed out");

        res.err             = ERR_DSC_CELLULAR;
        res.detail.cellular = CELL_ERR_INIT;

        break;

    default:

        LOG_ERROR("Network: unexpected open status=%d", (int)status);

        res.err             = ERR_DSC_CELLULAR;
        res.detail.cellular = CELL_ERR_INIT;

        break;
    }

    getEventloop()->unregisterChecker(checkInitResult);

    finishInit(res);
}

/**************** Cellular initialization ****************/

static Result_t initCellular(void) {

    Result_t res = {.err = ERR_DSC_OK};

    if (sys()->module.wifi) {

        int err = OOP_CALL(wifi(), close);

        if (err != WIFI_ERR_OK) {

            LOG_ERROR("Network: WiFi close failed, err=%d", err);

            res.err         = ERR_DSC_WIFI;
            res.detail.wifi = err;

            return res;
        }
    }

    CellErr_t err = cellular()->startOpen();

    if (err != CELL_ERR_PENDING) {

        LOG_ERROR("Network: cellular open rejected, err=%d", (int)err);

        res.err             = ERR_DSC_CELLULAR;
        res.detail.cellular = err;

        return res;
    }

    getEventloop()->registerChecker(checkInitResult);

    LOG_TRACE("Network: waiting for cellular initialization");

    return res;
}

/**************** WiFi initialization ****************/

static Result_t initWifi(void) {

    Result_t res = {.err = ERR_DSC_OK};

    if (sys()->module.gprs) {

        CellErr_t err = cellular()->closeModule();

        if (err != CELL_ERR_OK) {

            LOG_ERROR("Network: cellular close failed, err=%d", (int)err);

            res.err             = ERR_DSC_CELLULAR;
            res.detail.cellular = err;

            return res;
        }
    }

    int err = OOP_CALL(wifi(), init);

    if (err != WIFI_ERR_OK) {

        LOG_ERROR("Network: WiFi initialization failed, err=%d", err);

        res.err         = ERR_DSC_WIFI;
        res.detail.wifi = err;

        return res;
    }

    LOG_TRACE("Network: WiFi initialized");

    return res;
}

/**************** Public initialization ****************/

static Result_t startInit(NetRoute_t route) {

    Result_t res = {.err = ERR_DSC_OK};

    /*
     * Reject competing operations without overwriting
     * the result of an existing operation.
     */
    if (isInitializing() || isCellularBusy()) {

        LOG_WARN("Network: initialization rejected, busy");

        res.err = ERR_DSC_DEVICE;

        return res;
    }

    if (!isRouteSupported(route)) {

        LOG_ERROR("Network: unsupported route=%d", (int)route);

        res.err = ERR_DSC_DEVICE;

        finishInit(res);

        return res;
    }

    initResult = res;
    initStatus = NET_INIT_PENDING;

    LOG_TRACE("Network: initialization started, route=%d", (int)route);

    /*
     * Configure the route first, following the
     * legacy initialization sequence.
     */
    res = applyRoute(route);

    if (res.err != ERR_DSC_OK) {

        finishInit(res);

        return res;
    }

    switch (route) {

    case NET_ROUTE_CELLULAR:

        res = initCellular();

        if (res.err != ERR_DSC_OK) {
            finishInit(res);
        }

        /*
         * On successful request acceptance,
         * initStatus remains NET_INIT_PENDING.
         */
        return res;

    case NET_ROUTE_WIFI:

        res = initWifi();

        finishInit(res);

        return res;

    default:

        res.err = ERR_DSC_DEVICE;

        finishInit(res);

        return res;
    }
}

/**************** Constructor ****************/

OOP_CTOR(Network) {

    self->startInit      = startInit;
    self->getInitStatus  = getInitStatus;
    self->getInitResult  = getInitResult;
    self->isInitializing = isInitializing;

    self->setRoute = setRoute;
}

Network* network(void) {

    CALL_ONCE(
#ifdef DEVICE_TRENDITT3RTOS
        constructT3Rtos();
#else
#error Device network driver is undefined.
#endif
    );

    return __network;
}