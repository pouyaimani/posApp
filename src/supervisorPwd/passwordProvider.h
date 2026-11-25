#ifndef PASSWORD_PROVIDER_H
#define PASSWORD_PROVIDER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/** Password roles recognized by the application. */
typedef enum {
    PASSWORD_ROLE_MANAGER = 0,
    PASSWORD_ROLE_SUPERVISOR,
    PASSWORD_ROLE_OPERATOR,
    PASSWORD_ROLE_TECHNICIAN,
    PASSWORD_ROLE_COUNT
} PasswordRole_t;

/** Only PASSWORD_RESULT_SUCCESS permits access. */
typedef enum {
    PASSWORD_RESULT_SUCCESS = 0,
    PASSWORD_RESULT_DENIED,
    PASSWORD_RESULT_INVALID_PARAMETER,
    PASSWORD_RESULT_NOT_SUPPORTED,
    PASSWORD_RESULT_NOT_CONFIGURED,
    PASSWORD_RESULT_UNAVAILABLE,
    PASSWORD_RESULT_LOCKED,
    PASSWORD_RESULT_ERROR
} PasswordResult_t;

/** Character set accepted by the password input. */
typedef enum {
    PASSWORD_INPUT_NUMERIC = 0,
    PASSWORD_INPUT_ALPHANUMERIC,
    PASSWORD_INPUT_TEXT
} PasswordInputType_t;

/** Provider-defined input requirements; lengths are measured in bytes. */
typedef struct {
    PasswordInputType_t type;
    size_t              minLength;
    size_t              maxLength;
    bool                masked;
    bool                showSerialNumber;
    bool                showDateTime;
} PasswordInputConfig;

/**
 * @brief Password verification request.
 *
 * The caller owns passwordLength readable bytes at password. No terminating
 * NUL is required. Providers must not modify, retain or log this buffer.
 */
typedef struct {
    PasswordRole_t role;
    const char*    password;
    size_t         passwordLength;
} PasswordRequest;

/** Common interface implemented by each PSP password provider. */
typedef struct {
    PasswordResult_t (*getInputConfig)(void* context, PasswordRole_t role,
                                       PasswordInputConfig* config);
    PasswordResult_t (*verify)(void* context, const PasswordRequest* request);
    /** Optional lifecycle hook for providers with resources. */
    void (*deinit)(void* context);
} PasswordProviderApi;

/** The API and context must remain valid until the provider is released. */
typedef struct {
    const PasswordProviderApi* api;
    void*                      context;
} PasswordProvider;

#endif /* PASSWORD_PROVIDER_H */
