#include "nth_transport.h"
#include "nth_config.h"

#include <errno.h>
#include <string.h>
#include "network/network.h"
#include "error.h"

#define ZERO_TIME_OUT 30000

#define SOCKET_CLOSE_ATTEMPTS 3

static int sys_sock_connect(const char* host, uint16_t port) {
    RETURN_VALUE_IF_NULL(host, ;, ERR_NULL_PARAMETER);
    LOG_NTH("opening new socket...");
    SocketAddr_t addr;
    addr.family = NET_AF_INET;
    snprintf(addr.ip, sizeof(addr.ip), "%s", host);
    addr.port         = port;
    SocketType_t type = NET_STREAM;
    LOG_NTH("host ip = %s", addr.ip);
    LOG_NTH("host port = %d", addr.port);
    int fd = OOP_CALL(network(), create, &addr, type);

    LOG_NTH("new socket result fd=%d", fd);
    return fd;
}

static int sys_sock_send(int fd, const void* buf, size_t len) {
    return OOP_CALL(network(), send, fd, buf, len, ZERO_TIME_OUT);
}

// static int sys_sock_recv(int fd, void* buf, size_t len) {
//     return OOP_CALL(network(), receive, fd, buf, len);
// }

static NthIoStatus sys_sock_recv(int fd, void* buf, size_t capacity,
                                 size_t* bytesReceived) {
    int ret;

    if (fd < 0 || buf == NULL || bytesReceived == NULL || capacity == 0U)
        return NTH_IO_ERROR;

    *bytesReceived = 0U;

    ret = OOP_CALL(network(), receive, fd, buf, capacity);

    if (ret > 0) {

        if ((size_t)ret > capacity)
            return NTH_IO_ERROR;

        *bytesReceived = (size_t)ret;

        return NTH_IO_DATA;
    }

    if (ret < 0)
        return NTH_IO_ERROR;

    /*
     * Your network receive contract says zero can mean
     * "nothing available yet", so inspect socket state.
     */
    {
        SocketStatus_t status = OOP_CALL(network(), getStatus, fd);

        if (status == NET_STATUS_DISCONNECTED)
            return NTH_IO_CLOSED;
    }

    return NTH_IO_WOULD_BLOCK;
}

static int sys_sock_poll(int fd, uint32_t timeoutMs) {
    SocketStatus_t st = OOP_CALL(network(), getStatus, fd);
    if (st != NET_STATUS_CONNECTING) {
        LOG_NTH("socket connect status = %d", st);
        return st == NET_STATUS_CONNECTED ? 1 : -1;
    }
    return 0;
}

// static int sys_sock_close(int fd) {
//     int            ret;
//     SocketStatus_t st = OOP_CALL(network(), getStatus, fd);
//     while (st == NET_STATUS_CONNECTED) {
//         ret = OOP_CALL(network(), close, fd);
//         st  = OOP_CALL(network(), getStatus, fd);
//     }
//     LOG_NTH("socket connect status = %d", st);
//     return ret;
// }

static int sys_sock_close(int fd) {
    if (fd < 0)
        return -1;

    // SocketStatus_t st = OOP_CALL(network(), getStatus, fd);

    // if (st == NET_STATUS_DISCONNECTED)
    //     return 0;
    for (size_t i = 0; i < SOCKET_CLOSE_ATTEMPTS; i++) {
        NetError_t err = OOP_CALL(network(), close, fd);
        if (err == NET_ERR_OK) {
            return 0;
        }
        OOP_CALL(sys(), sleep, 400);
    }

    // assure socket is closed completely.. t3 wont work without this delay
    return -1;
}

NthTransport sysTransport = {.connect = sys_sock_connect,
                             .send    = sys_sock_send,
                             .recv    = sys_sock_recv,
                             .poll    = sys_sock_poll,
                             .close   = sys_sock_close};