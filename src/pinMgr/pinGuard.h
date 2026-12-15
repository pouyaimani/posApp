#ifndef PIN_GUARD_H_
#define PIN_GUARD_H_

#include <stdbool.h>
#include <stdint.h>

#include "error.h"
#include "oop.h"

/**
 * Identifies an independent PIN protection group.
 *
 * Each protected credential has its own persistent
 * attempt counter and maximum allowed attempts.
 */
typedef enum {
    PIN_GUARD_NONE = 0, /* Guard protection disabled. */
    PIN_GUARD_ADMIN,    /* Administrator PIN. */
    PIN_GUARD_MERCHANT, /* Merchant PIN. */

    PIN_GUARD_COUNT /* Number of guard identifiers. */
} PinGuardId;

typedef struct {
    /**
     * Load persistent attempt counters from storage.
     *
     * Must be called before using protected guards.
     * Guards remain locked if initialization fails.
     *
     * @return ERR_OK on success, otherwise an error.
     */
    OOP_METHOD(Error_t, init, void);

    /**
     * Reserve and persist one verification attempt.
     *
     * Must be called before verifying the actual PIN.
     * Fails if the guard is locked or unavailable.
     *
     * @param id Guard identifier.
     * @return ERR_OK if verification may proceed.
     */
    OOP_METHOD(Error_t, registerAttempt, PinGuardId id);

    /**
     * Determine whether a guard prevents PIN verification.
     *
     * Uninitialized or invalid protected guards are
     * considered locked.
     *
     * @param id Guard identifier.
     * @return true if verification is prohibited.
     */
    OOP_METHOD(bool, isLocked, PinGuardId id);

    /**
     * Get the number of remaining verification attempts.
     *
     * @param id Guard identifier.
     * @return Remaining attempts, or zero if locked,
     *         invalid or protection is disabled.
     */
    OOP_METHOD(uint8_t, getRemainingAttempts, PinGuardId id);

    /**
     * Clear and persist the attempt counter.
     *
     * Used after successful PIN verification or an
     * independently authorized unlock operation.
     *
     * @param id Guard identifier.
     * @return ERR_OK on success, otherwise an error.
     */
    OOP_METHOD(Error_t, reset, PinGuardId id);

} PinGuard;

/**
 * Get the singleton PinGuard instance.
 *
 * All methods must be called from the same thread.
 */
PinGuard* pinGuard(void);

#endif /* PIN_GUARD_H_ */