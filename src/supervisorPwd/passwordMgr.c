#include "passwordMgr.h"
#include "utility/utility.h"

#if PSP_SELECTED == PSP_PNA
#include "providers/passwordPna.h"
#else
#error "PSP password provider is undefined or not implemented."
#endif

/* An empty provider denotes an uninitialized manager. */
static PasswordProvider provider = {0};

/** Construct the provider selected by the application build. */
static PasswordResult_t constructProvider(PasswordProvider* instance) {
#if PSP_SELECTED == PSP_PNA
    return passwordPnaConstruct(instance);
#else
#error "PSP password provider is undefined or not implemented."
#endif
}

/** Check that the role belongs to the public role enumeration. */
static bool isRoleValid(PasswordRole_t role) {
    return (unsigned int)role < (unsigned int)PASSWORD_ROLE_COUNT;
}

/** Check the consistency of a provider's input configuration. */
static bool isInputConfigValid(const PasswordInputConfig* config) {
    if (config->minLength == 0U || config->minLength > config->maxLength)
        return false;

    switch (config->type) {
    case PASSWORD_INPUT_NUMERIC:
    case PASSWORD_INPUT_ALPHANUMERIC:
    case PASSWORD_INPUT_TEXT:
        return true;
    default:
        return false;
    }
}

/** Check input requirements before invoking the provider. */
static bool isPasswordFormatValid(const PasswordRequest*     request,
                                  const PasswordInputConfig* config) {
    if (request->passwordLength < config->minLength ||
        request->passwordLength > config->maxLength)
        return false;

    for (size_t i = 0U; i < request->passwordLength; ++i) {
        const char ch = request->password[i];

        if (ch == '\0')
            return false;

        switch (config->type) {
        case PASSWORD_INPUT_NUMERIC:
            if (!isDigit(ch))
                return false;
            break;
        case PASSWORD_INPUT_ALPHANUMERIC:
            if (!isAlphaNumeric((unsigned char)ch))
                return false;
            break;
        case PASSWORD_INPUT_TEXT:
            break;
        default:
            return false;
        }
    }

    return true;
}

PasswordResult_t passwordMgrInit(void) {
    if (passwordMgrIsReady())
        return PASSWORD_RESULT_SUCCESS;

    PasswordProvider instance = {0};
    PasswordResult_t result   = constructProvider(&instance);

    if (result != PASSWORD_RESULT_SUCCESS)
        return result;

    if (!instance.api || !instance.api->getInputConfig ||
        !instance.api->verify) {
        if (instance.api && instance.api->deinit)
            instance.api->deinit(instance.context);
        return PASSWORD_RESULT_ERROR;
    }

    provider = instance;
    return PASSWORD_RESULT_SUCCESS;
}

void passwordMgrDeinit(void) {
    PasswordProvider instance = provider;
    provider                  = (PasswordProvider){0};

    if (instance.api && instance.api->deinit)
        instance.api->deinit(instance.context);
}

bool passwordMgrIsReady(void) { return provider.api != NULL; }

PasswordResult_t passwordMgrGetInputConfig(PasswordRole_t       role,
                                           PasswordInputConfig* config) {
    if (!config)
        return PASSWORD_RESULT_INVALID_PARAMETER;

    *config = (PasswordInputConfig){0};

    if (!isRoleValid(role))
        return PASSWORD_RESULT_INVALID_PARAMETER;

    if (!passwordMgrIsReady())
        return PASSWORD_RESULT_NOT_CONFIGURED;

    PasswordInputConfig inputConfig = {0};
    PasswordResult_t    result =
        provider.api->getInputConfig(provider.context, role, &inputConfig);

    if (result != PASSWORD_RESULT_SUCCESS)
        return result;

    if (!isInputConfigValid(&inputConfig))
        return PASSWORD_RESULT_ERROR;

    *config = inputConfig;
    return PASSWORD_RESULT_SUCCESS;
}

PasswordResult_t passwordMgrVerify(const PasswordRequest* request) {
    if (!request || !request->password || !isRoleValid(request->role))
        return PASSWORD_RESULT_INVALID_PARAMETER;

    PasswordInputConfig config = {0};
    PasswordResult_t result = passwordMgrGetInputConfig(request->role, &config);

    if (result != PASSWORD_RESULT_SUCCESS)
        return result;

    if (!isPasswordFormatValid(request, &config))
        return PASSWORD_RESULT_DENIED;

    return provider.api->verify(provider.context, request);
}
