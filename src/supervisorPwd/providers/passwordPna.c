#include "passwordPna.h"

#include <string.h>

#include "sys/sys.h"
#include "utility/utility.h"
#include "utility/convert.h"
#include "utility/dt.h"
#include "logger.h"

#define PNA_PASSWORD_LENGTH       8U
#define PNA_PASSWORD_SEGMENT_SIZE 4U
#define PNA_SERIAL_SUFFIX_LENGTH  10U
#define PNA_SERIAL_BUFFER_SIZE    64U
#define PNA_PASSWORD_MODULUS      9999U

/**
 * @brief Read the device serial and extract its numeric suffix.
 *
 * Select the final ten characters BEFORE removing non-digits, matching
 * the PNA mechanism. Reject missing, empty or all-zero serial values.
 */
static bool readSerialNumber(uint64_t* serialNumber) {
    char serial[PNA_SERIAL_BUFFER_SIZE]        = {0};
    char digits[PNA_SERIAL_SUFFIX_LENGTH + 1U] = {0};

    if (!serialNumber)
        return false;

    SystemErr_t result = OOP_CALL(sys(), getSN, serial, sizeof(serial));

    if (result != SYS_ERR_OK) {
        LOG_ERROR("PasswordPna: getSN failed, result=%d", (int)result);
        return false;
    }

    if (!memchr(serial, '\0', sizeof(serial)) || serial[0] == '\0') {

        LOG_ERROR("PasswordPna: invalid serial number");
        return false;
    }

    const size_t length = strlen(serial);
    const char*  suffix = serial;

    if (length > PNA_SERIAL_SUFFIX_LENGTH)
        suffix += length - PNA_SERIAL_SUFFIX_LENGTH;

    removeNonDigits(suffix, digits, sizeof(digits));

    LOG_TRACE("PasswordPna: serial=[%s]", serial);
    LOG_TRACE("PasswordPna: suffix=[%s]", suffix);
    LOG_TRACE("PasswordPna: digits=[%s]", digits);

    uint64_t value = 0U;

    if (!str2u64(digits, &value) || value == 0U) {
        LOG_ERROR("PasswordPna: serial conversion failed");
        return false;
    }

    *serialNumber = value;

    return true;
}

/**
 * @brief Read a Gregorian RTC date as YYYYMMDD.
 *
 * The system returns YYMMDD; the PNA mechanism assumes 2000-2099.
 * Verify the exact RTC format before calling the shared date validator.
 */
static bool readGregorianDate(uint32_t* date) {
    if (!date)
        return false;

    const DateTime* dt = OOP_CALL(sys(), getDateTime);

    if (!dt) {
        LOG_ERROR("PasswordPna: RTC returned NULL");
        return false;
    }

    LOG_TRACE("PasswordPna: RTC date=[%.6s]", dt->date);

    if (dt->date[6] != '\0') {
        LOG_ERROR("PasswordPna: invalid RTC date length");
        return false;
    }

    char dateString[9] = "20";

    for (size_t i = 0U; i < 6U; ++i) {
        if (!isDigit(dt->date[i])) {
            LOG_ERROR("PasswordPna: invalid RTC digit at %u", (unsigned int)i);
            return false;
        }

        dateString[i + 2U] = dt->date[i];
    }

    LOG_TRACE("PasswordPna: Gregorian date=[%s]", dateString);

    if (!dateValidate(dateString)) {
        LOG_ERROR("PasswordPna: date validation failed");
        return false;
    }

    if (!stringToNumber(dateString, date, TYPE_UINT32)) {
        LOG_ERROR("PasswordPna: date conversion failed");
        return false;
    }

    return true;
}

/** Parse a four-character decimal segment in reverse character order. */
static bool parseReversedSegment(const char* segment, uint32_t* value) {
    uint32_t number = 0U;

    for (size_t i = PNA_PASSWORD_SEGMENT_SIZE; i > 0U; --i) {
        const char ch = segment[i - 1U];
        if (!isDigit(ch))
            return false;
        number = number * 10U + (uint32_t)(ch - '0');
    }

    *value = number;
    return true;
}

/** Verify a manager password using the PNA compatibility algorithm. */
static bool verifyManagerPassword(uint64_t serialNumber, uint32_t date,
                                  const char* password) {
    uint32_t verificationCode = 0U;
    uint32_t divisor          = 0U;

    if (!parseReversedSegment(password, &verificationCode) ||
        !parseReversedSegment(password + PNA_PASSWORD_SEGMENT_SIZE, &divisor) ||
        divisor == 0U)
        return false;

    /* Ten serial digits multiplied by eight date digits fit in uint64_t. */
    const uint64_t product = serialNumber * (uint64_t)date;
    const uint32_t expectedCode =
        (uint32_t)((product / divisor) % PNA_PASSWORD_MODULUS);

    return verificationCode == expectedCode;
}

/** Return the PNA manager password input requirements. */
static PasswordResult_t getInputConfig(void* context, PasswordRole_t role,
                                       PasswordInputConfig* config) {
    (void)context;

    if (!config)
        return PASSWORD_RESULT_INVALID_PARAMETER;

    *config = (PasswordInputConfig){0};
    if (role != PASSWORD_ROLE_MANAGER)
        return PASSWORD_RESULT_NOT_SUPPORTED;

    *config = (PasswordInputConfig){.type             = PASSWORD_INPUT_NUMERIC,
                                    .minLength        = PNA_PASSWORD_LENGTH,
                                    .maxLength        = PNA_PASSWORD_LENGTH,
                                    .masked           = true,
                                    .showSerialNumber = true,
                                    .showDateTime     = true};

    return PASSWORD_RESULT_SUCCESS;
}

/** Retrieve system information and verify the supplied password. */
static PasswordResult_t verify(void* context, const PasswordRequest* request) {

    VAR_UNUSED(context);

    if (!request || !request->password)
        return PASSWORD_RESULT_INVALID_PARAMETER;

    if (request->role != PASSWORD_ROLE_MANAGER)
        return PASSWORD_RESULT_NOT_SUPPORTED;

    if (request->passwordLength != PNA_PASSWORD_LENGTH)
        return PASSWORD_RESULT_DENIED;

    uint64_t serialNumber = 0U;
    uint32_t date         = 0U;

    if (!readSerialNumber(&serialNumber)) {
        LOG_ERROR("PasswordPna: cannot read serial number");
        return PASSWORD_RESULT_UNAVAILABLE;
    }

    if (!readGregorianDate(&date)) {
        LOG_ERROR("PasswordPna: cannot read Gregorian date");
        return PASSWORD_RESULT_UNAVAILABLE;
    }

    LOG_TRACE("PasswordPna: date=%lu", date);

    bool verified =
        verifyManagerPassword(serialNumber, date, request->password);

    LOG_TRACE("PasswordPna: verified=%d", (int)verified);

    return verified ? PASSWORD_RESULT_SUCCESS : PASSWORD_RESULT_DENIED;
}

/* PNA needs no private context or teardown operation. */
static const PasswordProviderApi api = {
    .getInputConfig = getInputConfig, .verify = verify, .deinit = NULL};

PasswordResult_t passwordPnaConstruct(PasswordProvider* provider) {
    if (!provider)
        return PASSWORD_RESULT_INVALID_PARAMETER;

    *provider = (PasswordProvider){.api = &api, .context = NULL};
    return PASSWORD_RESULT_SUCCESS;
}
