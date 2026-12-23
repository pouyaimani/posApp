#ifndef LOGGER_H
#define LOGGER_H

#define USE_LOG 1

#include <stdarg.h>
#include <stdbool.h>
#include <time.h>
#include <stddef.h>
#include "oop.h"

#if USE_LOG

#define LOG_LEV_TRACE 0
#define LOG_LEV_DEBUG 1
#define LOG_LEV_INFO  2
#define LOG_LEV_WARN  3
#define LOG_LEV_ERROR 4
#define LOG_LEV_FATAL 5

#define LOG_COLOR_RESET "\x1b[0m"

#define LOG_COLOR_TRACE "\x1b[90m" // Gray
#define LOG_COLOR_DEBUG "\x1b[36m" // Cyan
#define LOG_COLOR_INFO  "\x1b[32m" // Green
#define LOG_COLOR_WARN  "\x1b[33m" // Yellow
#define LOG_COLOR_ERROR "\x1b[31m" // Red
#define LOG_COLOR_FATAL "\x1b[91m" // Bright Red

#define LOG_COLOR_RED LOG_COLOR_ERROR

#define LOG_LEVEL LOG_LEV_TRACE

OOP_DECLARE_CLASS(DateTime);
OOP_DECLARE_CLASS(System);

/* Writer interface (device-specific) */
typedef struct {
    void (*write)(System* sys, const char* data, size_t len, void* udata);
    void* udata;
} LogWriter_t;

/* Logger configuration */
typedef struct {
    LogWriter_t writer;
    DateTime* (*getDateTime)(System* sys);
} LogConfig_t;

OOP_CLASS(Logger) {
    OOP_METHOD(void, init, const LogConfig_t*);
    OOP_METHOD(void, log, const char* file, int logLevel, int line,
               const char* fmt, ...);
    LogConfig_t cfg;
};

Logger* logger();

/**********************
 *      MACROS
 **********************/
#ifndef LOG_TRACE
#if LOG_LEVEL <= LOG_LEV_TRACE
#define LOG_TRACE(...)                                                         \
    logger()->log(__FILE__, LOG_LEV_TRACE, __LINE__, __VA_ARGS__)
#else
#define LOG_TRACE(...)                                                         \
    do {                                                                       \
    } while (0)
#endif
#endif

#ifndef LOG_DEBUG
#if LOG_LEVEL <= LOG_LEV_DEBUG
#define LOG_DEBUG(...)                                                         \
    logger()->log(__FILE__, LOG_LEV_DEBUG, __LINE__, __VA_ARGS__)
#else
#define LOG_DEBUG(...)                                                         \
    do {                                                                       \
    } while (0)
#endif
#endif

#ifndef LOG_INFO
#if LOG_LEVEL <= LOG_LEV_INFO
#define LOG_INFO(...)                                                          \
    logger()->log(__FILE__, LOG_LEV_INFO, __LINE__, __VA_ARGS__)
#else
#define LOG_INFO(...)                                                          \
    do {                                                                       \
    } while (0)
#endif
#endif

#ifndef LOG_WARN
#if LOG_LEVEL <= LOG_LEV_WARN
#define LOG_WARN(...)                                                          \
    logger()->log(__FILE__, LOG_LEV_WARN, __LINE__, __VA_ARGS__)
#else
#define LOG_WARN(...)                                                          \
    do {                                                                       \
    } while (0)
#endif
#endif

#ifndef LOG_ERROR
#if LOG_LEVEL <= LOG_LEV_ERROR
#define LOG_ERROR(...)                                                         \
    logger()->log(__FILE__, LOG_LEV_ERROR, __LINE__, __VA_ARGS__)
#else
#define LOG_ERROR(...)                                                         \
    do {                                                                       \
    } while (0)
#endif
#endif

#ifndef LOG_FATAL
#if LOG_LEVEL < LOG_LEV_FATAL
#define LOG_FATAL(...)                                                         \
    logger()->log(__FILE__, LOG_LEV_FATAL, __LINE__, __VA_ARGS__)
#else
#define LOG_FATAL(...)                                                         \
    do {                                                                       \
    } while (0)
#endif
#endif

#else /*USE_LOG*/

/*Do nothing if `LV_USE_LOG 0`*/
#define LOG_TRACE(...)                                                         \
    do {                                                                       \
    } while (0)
#define LOG_DEBUG(...)                                                         \
    do {                                                                       \
    } while (0)
#define LOG_INFO(...)                                                          \
    do {                                                                       \
    } while (0)
#define LOG_WARN(...)                                                          \
    do {                                                                       \
    } while (0)
#define LOG_ERROR(...)                                                         \
    do {                                                                       \
    } while (0)
#define LOG_FATAL(...)                                                         \
    do {                                                                       \
    } while (0)
#endif /*USE_LOG*/

#define TRACE_POINT                                                            \
    for (int i = 0; i < 10; i++)                                               \
    LOG_DEBUG("========== %s:%d ==========", __func__, __LINE__)

/*=====================================================
 *
 *                  Module loggers
 *
 *=====================================================*/

#define LOGGER_ENABLE_PED     0
#define LOGGER_ENABLE_FILE    0
#define LOGGER_ENABLE_ISO8583 1
#define LOGGER_ENABLE_NFC     0
#define LOGGER_ENABLE_TMS     0
#define LOGGER_ENABLE_TXN     0
#define LOGGER_ENABLE_EMV     0
#define LOGGER_ENABLE_EVL     0
#define LOGGER_ENABLE_WAC     0
#define LOGGER_ENABLE_EDB     0
#define LOGGER_ENABLE_MENUMGR 0
#define LOGGER_ENABLE_INPMGR  0
#define LOGGER_ENABLE_PINMGR  0
#define LOGGER_ENABLE_CELL    0
#define LOGGER_ENABLE_WIFI    1
#define LOGGER_ENABLE_NETMGR  1
#define LOGGER_ENABLE_PRINTER 0
#define LOGGER_ENABLE_NET     0
#define LOGGER_ENABLE_UTIL    0
#define LOGGER_ENABLE_INFMGR  0
#define LOGGER_ENABLE_REC     0
#define LOGGER_ENABLE_UI      0
#define LOGGER_ENABLE_NTH     0
#define LOGGER_ENABLE_SPWD    0

#if LOGGER_ENABLE_PED
#define LOG_PED(...) LOG_TRACE(__VA_ARGS__)
#else
#define LOG_PED(...) ;
#endif

#if LOGGER_ENABLE_FILE
#define LOG_FILE(...) LOG_TRACE(__VA_ARGS__)
#else
#define LOG_FILE(...) ;
#endif

#if LOGGER_ENABLE_ISO8583
#define LOG_ISO(...) LOG_TRACE(__VA_ARGS__)
#else
#define LOG_ISO(...) ;
#endif

#if LOGGER_ENABLE_NFC
#define LOG_NFC(...) LOG_TRACE(__VA_ARGS__)
#else
#define LOG_NFC(...) ;
#endif

#if LOGGER_ENABLE_TMS
#define LOG_TMS(...) LOG_TRACE(__VA_ARGS__)
#else
#define LOG_TMS(...) ;
#endif

#if LOGGER_ENABLE_TXN
#define LOG_TXN(...) LOG_TRACE(__VA_ARGS__)
#else
#define LOG_TXN(...) ;
#endif

#if LOGGER_ENABLE_EMV
#define LOG_EMV(...) LOG_TRACE(__VA_ARGS__)
#else
#define LOG_EMV(...) ;
#endif

#if LOGGER_ENABLE_EVL
#define LOG_EVL(...) LOG_TRACE(__VA_ARGS__)
#else
#define LOG_EVL(...) ;
#endif

#if LOGGER_ENABLE_WAC
#define LOG_WAC(...) LOG_TRACE(__VA_ARGS__)
#else
#define LOG_WAC(...) ;
#endif

#if LOGGER_ENABLE_EDB
#define LOG_EDB(...) LOG_TRACE(__VA_ARGS__)
#else
#define LOG_EDB(...) ;
#endif

#if LOGGER_ENABLE_MENUMGR
#define LOG_MENUMGR(...) LOG_TRACE(__VA_ARGS__)
#else
#define LOG_MENUMGR(...) ;
#endif

#if LOGGER_ENABLE_INPMGR
#define LOG_INPMGR(...) LOG_TRACE(__VA_ARGS__)
#else
#define LOG_INPMGR(...) ;
#endif

#if LOGGER_ENABLE_PINMGR
#define LOG_PINMGR(...) LOG_TRACE(__VA_ARGS__)
#else
#define LOG_PINMGR(...) ;
#endif

#if LOGGER_ENABLE_CELL
#define LOG_CELL(...) LOG_TRACE(__VA_ARGS__)
#else
#define LOG_CELL(...) ;
#endif

#if LOGGER_ENABLE_WIFI
#define LOG_WIFI(...) LOG_TRACE(__VA_ARGS__)
#else
#define LOG_WIFI(...) ;
#endif

#if LOGGER_ENABLE_NETMGR
#define LOG_NETMGR(...) LOG_TRACE(__VA_ARGS__)
#else
#define LOG_NETMGR(...) ;
#endif

#if LOGGER_ENABLE_PRINTER
#define LOG_PRNT(...) LOG_TRACE(__VA_ARGS__)
#else
#define LOG_PRNT(...) ;
#endif

#if LOGGER_ENABLE_NET
#define LOG_NET(...) LOG_TRACE(__VA_ARGS__)
#else
#define LOG_NET(...) ;
#endif

#if LOGGER_ENABLE_UTIL
#define LOG_UTIL(...) LOG_TRACE(__VA_ARGS__)
#else
#define LOG_UTIL(...) ;
#endif

#if LOGGER_ENABLE_INFMGR
#define LOG_INFMGR(...) LOG_TRACE(__VA_ARGS__)
#else
#define LOG_INFMGR(...) ;
#endif

#if LOGGER_ENABLE_REC
#define LOG_REC(...) LOG_TRACE(__VA_ARGS__)
#else
#define LOG_REC(...) ;
#endif

#if LOGGER_ENABLE_UI
#define LOG_UI(...) LOG_TRACE(__VA_ARGS__)
#else
#define LOG_UI(...) ;
#endif

#if LOGGER_ENABLE_NTH
#define LOG_NTH(...) LOG_TRACE(__VA_ARGS__)
#else
#define LOG_NTH(...) ;
#endif

#if LOGGER_ENABLE_SPWD
#define LOG_SPWD(...) LOG_TRACE(__VA_ARGS__)
#else
#define LOG_SPWD(...) ;
#endif

#endif