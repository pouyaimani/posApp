#include "pinGuard.h"

#include "common.h"
#include "logger.h"
#include "storage/storage.h"

/*
 * Trace policy:
 * - Log guard initialization and state transitions.
 * - Log attempt registration and counter resets.
 * - Log persistent storage operations and failures.
 * - Never log PIN contents or credential data.
 * - Avoid tracing read-only queries and polling.
 */

/* Dedicated persistent storage file for PIN guards. */
#define PIN_GUARD_FILE "/mtd0/pinGuard.dat"

/* Default counter representing a locked guard. */
#define PIN_GUARD_LOCKED_VALUE UINT8_MAX

/* Number of persistent storage descriptors. */
#define PIN_GUARD_DSC_COUNT (sizeof(descriptors) / sizeof(descriptors[0]))

/* Singleton instance. */
static PinGuard __pinGuard;

/**
 * Constant security configuration for each guard.
 */
typedef struct {
    uint8_t maxAttempts; /* Maximum allowed verification attempts. */
} PinGuardCfg;

/**
 * Persistent runtime data for each guard.
 */
typedef struct {
    uint8_t failedAttempts; /* Number of consumed attempts. */
} PinGuardData;

/* Indicates whether persistent guard data is available. */
static bool initialized = false;

/* Security policy for each guard identifier. */
static const PinGuardCfg guardCfg[PIN_GUARD_COUNT] = {
    [PIN_GUARD_NONE]     = {0u},
    [PIN_GUARD_ADMIN]    = {3u},
    [PIN_GUARD_MERCHANT] = {3u}};

/* Runtime attempt counters loaded from persistent storage. */
static PinGuardData guardData[PIN_GUARD_COUNT];

/*
 * Persistent storage schema.
 *
 * Default values intentionally represent locked guards.
 * Missing or corrupted storage must not unlock PINs.
 *
 * Descriptor IDs must remain stable across versions.
 */
static const DataDescriptor descriptors[] = {
    DSC_U8_ID(0x0001, guardData[PIN_GUARD_ADMIN].failedAttempts, "255"),

    DSC_U8_ID(0x0002, guardData[PIN_GUARD_MERCHANT].failedAttempts, "255")};

/**
 * Check whether an identifier represents a protected guard.
 *
 * PIN_GUARD_NONE is intentionally excluded.
 *
 * @param id Guard identifier.
 * @return true if the guard identifier is valid.
 */
static bool isValidGuard(PinGuardId id) {
    return id > PIN_GUARD_NONE && id < PIN_GUARD_COUNT &&
           guardCfg[id].maxAttempts > 0u;
}

/**
 * Persist all guard attempt counters.
 *
 * Disable protected guards if saving fails because
 * their persistent state can no longer be trusted.
 *
 * @return ERR_OK on success, otherwise a storage error.
 */
static Error_t saveGuards(void) {
    /* Result of the persistent storage operation. */
    Error_t err;

    LOG_PINMGR("pinGuard.saveGuards: saving guard data");

    err = storage()->save(descriptors, PIN_GUARD_DSC_COUNT, PIN_GUARD_FILE);

    if (err != ERR_OK) {
        initialized = false;

        LOG_PINMGR("pinGuard.saveGuards: failed; error=%d, "
                   "all protected guards disabled",
                   (int)err);

        return err;
    }

    LOG_PINMGR("pinGuard.saveGuards: completed successfully");

    return ERR_OK;
}

/**
 * Load all persistent guard counters.
 *
 * Protected guards remain unavailable until loading
 * completes successfully.
 *
 * @return ERR_OK on success, otherwise a storage error.
 */
static Error_t init(void) {
    /* Result of loading persistent guard data. */
    Error_t err;

    LOG_PINMGR("pinGuard.init: initializing");

    initialized = false;

    err = storage()->load(descriptors, PIN_GUARD_DSC_COUNT, PIN_GUARD_FILE);

    if (err != ERR_OK) {
        LOG_PINMGR("pinGuard.init: failed; error=%d", (int)err);

        return err;
    }

    initialized = true;

    LOG_PINMGR("pinGuard.init: completed successfully");

    return ERR_OK;
}

/**
 * Check whether verification is prohibited.
 *
 * Invalid guards or unavailable persistent states
 * must never permit verification.
 *
 * @param id Guard identifier.
 * @return true if PIN verification is prohibited.
 */
static bool isLocked(PinGuardId id) {
    if (id == PIN_GUARD_NONE)
        return false;

    if (!isValidGuard(id) || !initialized)
        return true;

    return guardData[id].failedAttempts >= guardCfg[id].maxAttempts;
}

/**
 * Calculate the number of remaining attempts.
 *
 * Return zero for locked, disabled or invalid guards.
 *
 * @param id Guard identifier.
 * @return Number of remaining verification attempts.
 */
static uint8_t getRemainingAttempts(PinGuardId id) {
    if (!isValidGuard(id) || isLocked(id))
        return 0u;

    return (uint8_t)(guardCfg[id].maxAttempts - guardData[id].failedAttempts);
}

/**
 * Consume one attempt and persist the updated counter.
 *
 * This method must succeed before the caller performs
 * actual PIN verification.
 *
 * The final allowed attempt can still be verified.
 *
 * @param id Guard identifier.
 * @return ERR_OK if verification may proceed.
 */
static Error_t registerAttempt(PinGuardId id) {
    /* Result of saving the updated attempt counter. */
    Error_t err;

    /* Disabled guards require no persistent operation. */
    if (id == PIN_GUARD_NONE)
        return ERR_OK;

    LOG_PINMGR("pinGuard.registerAttempt: requested; id=%d", (int)id);

    if (!isValidGuard(id)) {
        LOG_PINMGR("pinGuard.registerAttempt: rejected, invalid guard; id=%d",
                   (int)id);

        return ERR_BAD_PARAMETER;
    }

    if (!initialized) {
        LOG_PINMGR(
            "pinGuard.registerAttempt: rejected, guard not initialized; id=%d",
            (int)id);

        return ERR_NOK;
    }

    if (isLocked(id)) {
        LOG_PINMGR("pinGuard.registerAttempt: rejected, guard locked; id=%d",
                   (int)id);

        return ERR_NOK;
    }

    /* Consume an attempt before actual PIN verification. */
    guardData[id].failedAttempts++;

    err = saveGuards();

    if (err != ERR_OK) {
        LOG_PINMGR(
            "pinGuard.registerAttempt: persistence failed; id=%d error=%d",
            (int)id, (int)err);

        return err;
    }

    LOG_PINMGR("pinGuard.registerAttempt: attempt registered; "
               "id=%d consumed=%u max=%u remaining=%u",
               (int)id, (unsigned)guardData[id].failedAttempts,
               (unsigned)guardCfg[id].maxAttempts,
               (unsigned)getRemainingAttempts(id));

    /*
     * Reaching the limit prevents subsequent attempts.
     * The currently reserved attempt may still succeed.
     */
    if (isLocked(id)) {
        LOG_PINMGR("pinGuard.registerAttempt: attempt limit reached; id=%d",
                   (int)id);
    }

    return ERR_OK;
}

/**
 * Reset one guard's attempt counter.
 *
 * Calling this method unlocks the selected guard.
 * Other guards remain unchanged.
 *
 * The caller is responsible for reset authorization.
 *
 * @param id Guard identifier.
 * @return ERR_OK on success, otherwise an error.
 */
static Error_t reset(PinGuardId id) {
    /* Result of persisting the cleared counter. */
    Error_t err;

    /* Indicates whether the guard was locked before reset. */
    bool wasLocked;

    if (id == PIN_GUARD_NONE)
        return ERR_OK;

    LOG_PINMGR("pinGuard.reset: requested; id=%d", (int)id);

    if (!isValidGuard(id)) {
        LOG_PINMGR("pinGuard.reset: rejected, invalid guard; id=%d", (int)id);

        return ERR_BAD_PARAMETER;
    }

    if (!initialized) {
        LOG_PINMGR("pinGuard.reset: rejected, guard not initialized; id=%d",
                   (int)id);

        return ERR_NOK;
    }

    /* Avoid unnecessary persistent storage writes. */
    if (guardData[id].failedAttempts == 0u) {
        LOG_PINMGR("pinGuard.reset: skipped, counter already cleared; id=%d",
                   (int)id);

        return ERR_OK;
    }

    wasLocked = isLocked(id);

    /* Clear all previously consumed attempts. */
    guardData[id].failedAttempts = 0u;

    err = saveGuards();

    if (err != ERR_OK) {
        LOG_PINMGR("pinGuard.reset: persistence failed; id=%d error=%d",
                   (int)id, (int)err);

        return err;
    }

    LOG_PINMGR("pinGuard.reset: counter cleared; id=%d remaining=%u", (int)id,
               (unsigned)getRemainingAttempts(id));

    if (wasLocked) {
        LOG_PINMGR("pinGuard.reset: guard unlocked; id=%d", (int)id);
    }

    return ERR_OK;
}

/**
 * Initialize the PinGuard method table.
 */
OOP_CTOR(PinGuard) {
    self->init                 = init;
    self->registerAttempt      = registerAttempt;
    self->isLocked             = isLocked;
    self->getRemainingAttempts = getRemainingAttempts;
    self->reset                = reset;
}

/**
 * Return the singleton PinGuard instance.
 *
 * Construct the method table only once.
 *
 * @return Pointer to the singleton instance.
 */
PinGuard* pinGuard(void) {
    CALL_ONCE(OOP_CALL_CTOR(PinGuard, &__pinGuard););

    return &__pinGuard;
}