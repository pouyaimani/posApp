#ifndef PIN_MGR_H_
#define PIN_MGR_H_

#include <stdbool.h>
#include <stdint.h>

#include "inputMgr/inputMgr.h"
#include "phrases/phrases.h"
#include "pinGuard.h"

/* Application/admin keypad PINs only. Never use for EMV cardholder PINs. */
#define PIN_MGR_MAX_LEN 16U

/** Message displayed in InputMgr's info label when the submitted PIN is too
 * short. Override this macro in the project build for localized (e.g. Persian)
 * text. The text must be a string literal with static storage duration.
 */
#ifndef PIN_MGR_LENGTH_ERROR_TEXT
#define PIN_MGR_LENGTH_ERROR_TEXT phraseGetDef(PHRASE_SHORT_PIN_ERR)
#endif

/**
 * Format string displayed in the input information label
 * when persistent PIN attempt protection is enabled.
 *
 * Must be a string literal containing one %u specifier
 * for the number of remaining attempts.
 */
#ifndef PIN_MGR_ATTEMPTS_INFO_FMT
#define PIN_MGR_ATTEMPTS_INFO_FMT "%u فرصت باقی مانده"
#endif

typedef enum {
    /* Raw run(): entered PIN available during done(). */
    PIN_MGR_FINISHED,
    /* User canceled or input-provider startup failed. */
    PIN_MGR_CANCELED,
    /* A step timed out. */
    PIN_MGR_TIMEOUT,
    /* Malformed input or a failed intermediate start. */
    PIN_MGR_ERROR,
    /* runVerified(): original PIN accepted. */
    PIN_MGR_VALID,
    /* runVerified()/changePin(): original PIN rejected. */
    PIN_MGR_INVALID,
    /* changePin(): new PIN was committed successfully. */
    PIN_MGR_CHANGED,
    /* changePin(): new/confirmation PINs differ. */
    PIN_MGR_MISMATCH,
    /* changePin(): storage callback rejected new PIN. */
    PIN_MGR_UPDATE_FAILED,
    /* PIN verification is prohibited by the guard. */
    PIN_MGR_LOCKED,
    /* Failed to persist or update the PIN guard state. */
    PIN_MGR_GUARD_ERROR
} PinMgrResult;

/**
 * Check an existing application/admin PIN. The pointer is temporary;
 * never retain or trace it. Implement verification using secure credentials.
 */
typedef bool (*PinMgrVerify)(const char* pin, uint16_t pinLen, void* userData);

/**
 * Commit a fully confirmed new application/admin PIN to secure storage.
 * Must synchronously finish the update before returning true.
 * Return false on failure; never retain or log plaintext `newPin`.
 */
typedef bool (*PinMgrUpdate)(const char* newPin, uint16_t pinLen,
                             void* userData);

/**
 * For run(): PIN_MGR_FINISHED exposes `pin` only for this callback's duration.
 * For runVerified() and changePin(): `pin` is ALWAYS NULL and pinLen is zero.
 * Completion is once per accepted workflow, including cancel/timeout/failure.
 */
typedef void (*PinMgrDone)(PinMgrResult result, const char* pin,
                           uint16_t pinLen, void* userData);

/**
 * Three screen configurations, each copied by PinMgr on changePin().
 * - current: verify the existing PIN
 * - newPin: enter a replacement PIN
 * - confirm: repeat the replacement PIN
 * Each must be INPUT_TYPE_KEYPAD, PIN-masked, and within PIN_MGR_MAX_LEN.
 * newPin and confirm must use the same min/max length restrictions.
 * title/info strings inside InputCfg remain borrowed throughout the flow.
 */
typedef struct {
    InputCfg current;
    InputCfg newPin;
    InputCfg confirm;
} PinMgrChangeCfg;

typedef struct {

    Error_t (*init)(void);

    /** Collect an application PIN, without verifying it.
     * Short submissions show a length error and retry this input step.
     */
    bool (*run)(const InputCfg* cfg, PinMgrDone done, void* userData);

    /**
     * Collect and verify an application PIN with optional
     * persistent attempt protection.
     *
     * A protected attempt is consumed before verification.
     * Successful verification resets the attempt counter.
     *
     * Too-short submissions, cancellations and timeouts
     * do not consume verification attempts.
     *
     * If the guard is locked, completion is invoked
     * synchronously without opening the input screen.
     *
     * @param cfg       PIN input configuration.
     * @param guardId   Protection group, or PIN_GUARD_NONE
     *                  to disable attempt protection.
     * @param verify    Application PIN verification callback.
     * @param verifyData User data passed to the verifier.
     * @param done      Workflow completion callback.
     * @param userData  User data passed to completion.
     *
     * @return true if the workflow is accepted,
     *         false if the request is rejected.
     */
    bool (*runVerified)(const InputCfg* cfg, PinGuardId guardId,
                        PinMgrVerify verify, void* verifyData, PinMgrDone done,
                        void* userData);

    /**
     * Verify current PIN -> enter new PIN -> confirm new PIN -> commit.
     * Does not call `update` until all three steps succeed.
     * Short submissions retry the SAME stage, preserving any earlier stage.
     * On mismatch the workflow ends with PIN_MGR_MISMATCH; caller may retry.
     * `verifyData`, `updateData`, and `userData` must stay alive until done.
     * No completion callback is invoked if the initial request is rejected.
     * A synchronous provider-start failure can invoke done before returning.
     */
    bool (*changePin)(const PinMgrChangeCfg* cfg, PinMgrVerify verifyCurrent,
                      void* verifyData, PinMgrUpdate update, void* updateData,
                      PinMgrDone done, void* userData);

    /** True from accepted start until terminal completion. */
    bool (*isActive)(void);
} PinMgr;

/**
 * Single-threaded singleton; use on the UI/state-machine thread only.
 * The InputMgr in-place same-screen restart patch is required for changePin.
 */
PinMgr* pinMgr(void);

#endif /* PIN_MGR_H_ */
