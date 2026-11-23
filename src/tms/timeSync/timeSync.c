#include "timeSync.h"
#include "logger.h"
#include "infoMgr/infoMgr.h"
#include "phrases/phrases.h"
#include "utility/cJSON.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define TIME_SYNC_HEADER_CAPACITY 1024u
#define TIME_SYNC_BODY_CAPACITY   512u

/* Single-operation service: storage persists across all NTH callbacks. */
static HttpClient        probe;
static TmsTimeSyncResult timeSyncRes;
static TimeSyncCb        userCallBack;
static char              header_storage[TIME_SYNC_HEADER_CAPACITY];
static char              response_body[TIME_SYNC_BODY_CAPACITY];
static size_t            body_length;

static int two_digits(const char* p) {
    return (p[0] - '0') * 10 + (p[1] - '0');
}

static bool parse_timestamp(const char* text, TmsServerDateTime* dt) {
    TmsServerDateTime          value;
    static const unsigned char days_in_month[] = {31, 28, 31, 30, 31, 30,
                                                  31, 31, 30, 31, 30, 31};
    int                        max_day;
    size_t                     i;

    if (!text || !dt || strlen(text) != 19u || text[4] != '-' ||
        text[7] != '-' || text[10] != ' ' || text[13] != ':' || text[16] != ':')
        return false;

    for (i = 0; i < 19u; ++i) {
        if (i == 4u || i == 7u || i == 10u || i == 13u || i == 16u)
            continue;
        if (text[i] < '0' || text[i] > '9')
            return false;
    }

    value.year   = (text[0] - '0') * 1000 + (text[1] - '0') * 100 +
                   (text[2] - '0') * 10 + (text[3] - '0');
    value.month  = two_digits(text + 5);
    value.day    = two_digits(text + 8);
    value.hour   = two_digits(text + 11);
    value.minute = two_digits(text + 14);
    value.second = two_digits(text + 17);

    if (value.year < 1 || value.month < 1 || value.month > 12 ||
        value.hour > 23 || value.minute > 59 || value.second > 59)
        return false;

    max_day = days_in_month[value.month - 1];
    if (value.month == 2 && value.year % 4 == 0 &&
        (value.year % 100 != 0 || value.year % 400 == 0))
        ++max_day;
    if (value.day < 1 || value.day > max_day)
        return false;

    *dt = value;
    return true;
}

/* Preserve the previous validator's strict schema: no missing, duplicate,
 * or unexpected members. Remove this check if the API adds optional fields. */
static bool has_exact_keys(const cJSON* object, const char* const* keys,
                           size_t key_count) {
    const cJSON* item;
    uint32_t     seen = 0;
    size_t       i;

    if (!cJSON_IsObject(object) || key_count == 0u || key_count > 31u)
        return false;

    for (item = object->child; item; item = item->next) {
        if (!item->string)
            return false;
        for (i = 0; i < key_count; ++i) {
            if (strcmp(item->string, keys[i]) == 0)
                break;
        }
        if (i == key_count || (seen & ((uint32_t)1u << i)))
            return false;
        seen |= (uint32_t)1u << i;
    }
    return seen == (((uint32_t)1u << key_count) - 1u);
}

static bool validate_time_sync(const char* body, size_t body_len,
                               TmsServerDateTime* dt) {
    static const char* const root_keys[] = {"data", "message", "code", "rid"};
    static const char* const data_keys[] = {"ts"};
    cJSON*                   root        = NULL;
    const cJSON *            data, *ts, *message, *code, *rid;
    const char*              p;
    TmsServerDateTime        value;
    bool                     valid = false;

    /* probeBody always NUL-terminates within the fixed response buffer. */
    if (!body || !dt || body_len == 0u || body_len >= TIME_SYNC_BODY_CAPACITY ||
        body[body_len] != '\0' || memchr(body, '\0', body_len) != NULL)
        return false;

    /* Require complete JSON, rejecting trailing non-whitespace content. */
    root = cJSON_ParseWithOpts(body, NULL, 1);
    if (!root)
        return false;

    do {
        if (!has_exact_keys(root, root_keys,
                            sizeof(root_keys) / sizeof(root_keys[0])))
            break;

        data    = cJSON_GetObjectItemCaseSensitive(root, "data");
        message = cJSON_GetObjectItemCaseSensitive(root, "message");
        code    = cJSON_GetObjectItemCaseSensitive(root, "code");
        rid     = cJSON_GetObjectItemCaseSensitive(root, "rid");

        if (!cJSON_IsNumber(code) || code->valuedouble != 0.0 ||
            !cJSON_IsString(message) || !message->valuestring ||
            strcmp(message->valuestring, "OK") != 0 || !cJSON_IsString(rid) ||
            !rid->valuestring || !rid->valuestring[0] ||
            !has_exact_keys(data, data_keys,
                            sizeof(data_keys) / sizeof(data_keys[0])))
            break;

        for (p = rid->valuestring; *p; ++p) {
            if (*p < '0' || *p > '9')
                break;
        }
        if (*p != '\0')
            break;

        ts = cJSON_GetObjectItemCaseSensitive(data, "ts");
        if (!cJSON_IsString(ts) || !ts->valuestring ||
            !parse_timestamp(ts->valuestring, &value))
            break;

        *dt   = value;
        valid = true;
    } while (0);

    cJSON_Delete(root);
    return valid;
}

static void showConnecting(void) {
    SHOW_INFO(INFO_WAITING, phraseGetDef(PHRASE_CONNECTIING), "");
}

static void showSending(void) {
    SHOW_INFO(INFO_WAITING, phraseGetDef(PHRASE_SENDING_DATA), "");
}

static void showReceiving(void) {
    SHOW_INFO(INFO_WAITING, phraseGetDef(PHRASE_RECEIVING_DATA), "");
}

static void http_phase_changed(void* user, HttpClientPhase phase) {
    (void)user;
    switch (phase) {
    case HTTP_CLIENT_PHASE_CONNECTING:
        showConnecting();
        break;
    case HTTP_CLIENT_PHASE_SENDING:
        showSending();
        break;
    case HTTP_CLIENT_PHASE_RECEIVING:
        showReceiving();
        break;
    default:
        break;
    }
}

static int probeHeaders(void* user, const HttpResponse* response,
                        const struct phr_header* headers, size_t count) {
    HttpView encoding;
    (void)user;
    LOG_TRACE("Time sync HTTP: status=%u", response->status);
    /* Ignore informational 1xx responses, reject any non-200 final status. */
    if (response->status < 200)
        return 0;
    if (response->status != 200)
        return -1;
    if (http_find_header(headers, count, "Content-Encoding", &encoding) &&
        !http_view_equal_ci(encoding, "identity"))
        return -1;
    return 0;
}

static int probeBody(void* user, const uint8_t* bytes, size_t length) {
    (void)user;
    if (length > sizeof(response_body) - 1u - body_length ||
        (length != 0 && bytes == NULL))
        return -1;
    if (length != 0)
        memcpy(response_body + body_length, bytes, length);
    body_length += length;
    response_body[body_length] = '\0';
    return 0;
}

static void probeDone(HttpClient* client, const HttpClientStatus* status,
                      void* user) {
    TmsServerDateTime dt;
    bool              valid;
    (void)client;
    (void)user;

    valid = status->result == HTTP_CLIENT_OK && status->http_status == 200 &&
            status->http_result == HTTP_DONE &&
            validate_time_sync(response_body, body_length, &dt);

    timeSyncRes = valid ? TMS_TIME_SYNC_OK : TMS_TIME_SYNC_ERR;
    LOG_TRACE("Time sync: result=%d http=%u parser=%d nth=%d body=%lu",
              (int)status->result, status->http_status,
              (int)status->http_result, (int)status->nth_result,
              (unsigned long)body_length);
    if (valid) {
        LOG_TRACE("Validated server datetime: %04d-%02d-%02d %02d:%02d:%02d",
                  dt.year, dt.month, dt.day, dt.hour, dt.minute, dt.second);
        /* Set the terminal RTC from dt here, after confirming server timezone.
         */
    } else {
        LOG_TRACE("Time sync: response validation failed");
    }

    /* Preserve existing callback contract: raw JSON remains valid until next
     * start. */
    if (userCallBack)
        userCallBack(timeSyncRes, &dt);
}

HttpClientResult tmsTimeSyncStart(const char* host, uint16_t port,
                                  TimeSyncCb cb) {
    HttpClientRequest request;
    HttpHeader        headers[] = {
        {HTTP_VIEW_LITERAL("Accept"), HTTP_VIEW_LITERAL("application/json")},
        {HTTP_VIEW_LITERAL("Accept-Encoding"), HTTP_VIEW_LITERAL("identity")}};
    char             authority[NTH_MAX_HOST_LEN + 8];
    int              n;
    HttpClientResult result;

    if (probe.busy || probe.in_callback || probe.starting)
        return HTTP_CLIENT_BUSY;
    if (!host || !host[0] || !port)
        return HTTP_CLIENT_INVALID;
    n = snprintf(authority, sizeof(authority), "%s:%u", host, (unsigned)port);
    if (n < 0 || (size_t)n >= sizeof(authority))
        return HTTP_CLIENT_INVALID;

    memset(&request, 0, sizeof(request));
    body_length                  = 0;
    response_body[0]             = '\0';
    userCallBack                 = cb;
    request.connect_host         = host;
    request.port                 = port;
    request.timeout_ms           = 15000;
    request.request.method       = HTTP_GET;
    request.request.target.ptr   = "/api/ntp/sync";
    request.request.target.len   = sizeof("/api/ntp/sync") - 1u;
    request.request.host.ptr     = authority;
    request.request.host.len     = (size_t)n;
    request.request.headers      = headers;
    request.request.header_count = sizeof(headers) / sizeof(headers[0]);
    request.parser_options       = http_parser_options();
    request.parser_options.max_body_bytes = sizeof(response_body) - 1u;
    request.parser_options.max_wire_bytes = 16384;
    request.callbacks.on_headers          = probeHeaders;
    request.callbacks.on_body             = probeBody;
    request.on_done                       = probeDone;
    request.on_phase                      = http_phase_changed;

    result = http_client_start(&probe, &request, header_storage,
                               sizeof(header_storage));
    if (result != HTTP_CLIENT_OK) {
        /* A synchronous rejection does not call probeDone(). */
        LOG_TRACE("Time sync start rejected: result=%d parser=%d (%s)",
                  (int)result, (int)probe.status.http_result,
                  http_result_string(probe.status.http_result));
    }
    return result;
}

HttpClientResult tmsTimeSyncCancel(void) { return http_client_cancel(&probe); }
