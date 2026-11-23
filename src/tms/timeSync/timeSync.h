#ifndef TIME_SYNC_H
#define TIME_SYNC_H

#include "http/httpClient.h"

typedef enum { TMS_TIME_SYNC_OK, TMS_TIME_SYNC_ERR } TmsTimeSyncResult;

typedef void (*TimeSyncCb)(TmsTimeSyncResult res, void* user);

/* cJSON parses the structure; the timestamp still needs calendar validation. */
typedef struct {
    int year, month, day, hour, minute, second;
} TmsServerDateTime;

/* Call from the same task that calls nth.tick. Uses plain HTTP.
 * This only logs /api/ntp/sync; it does not change the device clock. */

HttpClientResult tmsTimeSyncStart(const char* host, uint16_t port,
                                  TimeSyncCb cb);
HttpClientResult tmsTimeSyncCancel(void);

#endif
