#ifndef ISO_APP_TRACE_H_
#define ISO_APP_TRACE_H_

/* Optional application-layer control-flow tracing.
 * Define ISO8583_TRACE_ENABLED=1 for all ISO application translation units
 * in a diagnostic build. Default/production builds compile out events.
 * This interface deliberately accepts no field contents, message contents,
 * identifiers, PIN/PED buffers, cryptographic material, or data pointers.
 * Only a source location, event and (for local status/boolean events) an
 * integer result defined by the local API are emitted. Existing diagnostic
 * calls elsewhere in the module are not filtered by this trace switch.
 */
#ifndef ISO8583_TRACE_ENABLED
#define ISO8583_TRACE_ENABLED 0
#endif

#if ISO8583_TRACE_ENABLED
#ifndef ISO8583_TRACE_SINK
#include "logger.h"
/* Override this function-like macro before including this header to route
 * the metadata to your diagnostic sink. It must not re-enter ISO code,
 * alter message state, or depend on transaction contents. Keep it bounded.
 * hasCode=0 means code is not a return value; it is ignored by the sink.
 */
#define ISO8583_TRACE_SINK(file, function, line, event, hasCode, code)         \
    do {                                                                       \
        if (hasCode) {                                                         \
            LOG_DEBUG("[ISO TRACE] %s:%u %s %s=%d", file, line, function,      \
                      event, code);                                            \
        } else {                                                               \
            LOG_DEBUG("[ISO TRACE] %s:%u %s %s", file, line, function, event); \
        }                                                                      \
    } while (0)
#endif

#define ISO_TRACE_EVENT(event)                                                 \
    ISO8583_TRACE_SINK(__FILE__, __func__, (unsigned)__LINE__, (event), 0, 0)
#define ISO_TRACE_CODE_EVENT(event, code)                                      \
    ISO8583_TRACE_SINK(__FILE__, __func__, (unsigned)__LINE__, (event), 1,     \
                       (int)(code))
#define ISO_TRACE_ENTER()            ISO_TRACE_EVENT("enter")
#define ISO_TRACE_LEAVE()            ISO_TRACE_EVENT("leave")
#define ISO_TRACE_POINT(event)       ISO_TRACE_EVENT(event)
#define ISO_TRACE_GUARD_STATUS(code) ISO_TRACE_CODE_EVENT("return-status", code)

/* Evaluate each return expression exactly once and only trace after it has
 * finished, so callers/callees remain correctly nested. The declared
 * return type preserves the normal C return conversion. Do not log generic
 * values because they could derive from payment data. */
#define ISO_TRACE_RETURN(type, expression)                                     \
    do {                                                                       \
        type iso_trace_return_value_ = (expression);                           \
        ISO_TRACE_EVENT("return");                                             \
        return iso_trace_return_value_;                                        \
    } while (0)
#define ISO_TRACE_RETURN_STATUS(type, expression)                              \
    do {                                                                       \
        type iso_trace_return_value_ = (expression);                           \
        ISO_TRACE_CODE_EVENT("return-status", iso_trace_return_value_);        \
        return iso_trace_return_value_;                                        \
    } while (0)
#define ISO_TRACE_RETURN_BOOL(type, expression)                                \
    do {                                                                       \
        type iso_trace_return_value_ = (expression);                           \
        ISO_TRACE_CODE_EVENT("return-bool", iso_trace_return_value_);          \
        return iso_trace_return_value_;                                        \
    } while (0)
#define ISO_TRACE_RETURN_VOID()                                                \
    do {                                                                       \
        ISO_TRACE_LEAVE();                                                     \
        return;                                                                \
    } while (0)
#else
/* No sink reference, formatted strings or evaluation of trace arguments in
 * a disabled build. Return macros collapse to their original C return. */
#define ISO_TRACE_ENTER()                         ((void)0)
#define ISO_TRACE_LEAVE()                         ((void)0)
#define ISO_TRACE_POINT(event)                    ((void)0)
#define ISO_TRACE_GUARD_STATUS(code)              ((void)0)
#define ISO_TRACE_RETURN(type, expression)        return (expression)
#define ISO_TRACE_RETURN_STATUS(type, expression) return (expression)
#define ISO_TRACE_RETURN_BOOL(type, expression)   return (expression)
#define ISO_TRACE_RETURN_VOID()                   return
#endif
#endif
