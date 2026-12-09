// #include "pedKeySet.h"
// #include "logger.h"

// #include "storage/storage.h"
// #include "dcfg.h"

// #define PED_KEYSET_FILE_ADDR USER_DATA_ROOT_DIR "ped_keyset.bin"

// #define PED_KEYSET_TAG_STATE 0x0501u

// static Error_t pedKeySetStorageSave(uint8_t state);
// static Error_t pedKeySetStorageLoad(uint8_t* state);

// Error_t pedKeySetGetState(PedKeySetState* state) {

//     uint8_t storedState;
//     Error_t ret;

//     if (!state)
//         return ERR_NULL_PARAMETER;

//     /*
//      * Fail closed by default.
//      */
//     *state = PED_KEYSET_UNAVAILABLE;

//     storedState = PED_KEYSET_UNAVAILABLE;

//     ret = pedKeySetStorageLoad(&storedState);

//     if (ret != ERR_OK) {

//         LOG_PED("PED[KEYSET] state load failed rc=%d", (int)ret);

//         return ret;
//     }

//     switch (storedState) {

//     case PED_KEYSET_UNAVAILABLE:
//     case PED_KEYSET_READY:
//     case PED_KEYSET_UPDATING:

//         *state = (PedKeySetState)storedState;

//         return ERR_OK;

//     default:

//         LOG_PED("PED[KEYSET] invalid stored state=%u",
//         (unsigned)storedState);

//         return ERR_NOK;
//     }
// }

// bool pedKeySetIsReady(void) {

//     PedKeySetState state;
//     Error_t        ret;

//     ret = pedKeySetGetState(&state);

//     if (ret != ERR_OK)
//         return false;

//     return state == PED_KEYSET_READY;
// }

// Error_t pedKeySetBeginUpdate(void) {

//     Error_t ret;

//     LOG_PED("PED[KEYSET] begin update");

//     /*
//      * Caller must own the transaction manager
//      * and have resolved pending transactions.
//      */
//     ret = pedKeySetStorageSave((uint8_t)PED_KEYSET_UPDATING);

//     if (ret != ERR_OK) {

//         LOG_PED("PED[KEYSET] cannot persist update rc=%d", (int)ret);

//         return ret;
//     }

//     LOG_PED("PED[KEYSET] financial operations blocked");

//     return ERR_OK;
// }

// Error_t pedKeySetCompleteUpdate(void) {

//     PedKeySetState state;
//     Error_t        ret;

//     ret = pedKeySetGetState(&state);

//     if (ret != ERR_OK)
//         return ret;

//     if (state != PED_KEYSET_UPDATING) {

//         LOG_PED("PED[KEYSET] invalid completion state");

//         return ERR_NOK;
//     }

//     /*
//      * Caller must have successfully installed
//      * and validated the complete key set.
//      */
//     ret = pedKeySetStorageSave((uint8_t)PED_KEYSET_READY);

//     if (ret != ERR_OK) {

//         LOG_PED("PED[KEYSET] activation failed rc=%d", (int)ret);

//         return ret;
//     }

//     LOG_PED("PED[KEYSET] key set ready");

//     return ERR_OK;
// }

// static Error_t pedKeySetStorageLoad(uint8_t* state) {

//     uint8_t storedState = PED_KEYSET_UNAVAILABLE;

//     DataDescriptor dsc = DSC_U8_ID(PED_KEYSET_TAG_STATE, storedState, "0");

//     Error_t ret;

//     if (!state)
//         return ERR_NULL_PARAMETER;

//     *state = PED_KEYSET_UNAVAILABLE;

//     ret = storage()->loadRecord(&dsc, PED_KEYSET_FILE_ADDR);

//     if (ret != ERR_OK) {

//         LOG_PED("PED[KEYSET] storage load failed rc=%d", (int)ret);

//         return ret;
//     }

//     if (storedState != PED_KEYSET_UNAVAILABLE &&
//         storedState != PED_KEYSET_READY && storedState !=
//         PED_KEYSET_UPDATING) {

//         LOG_PED("PED[KEYSET] invalid persisted state");

//         return ERR_NOK;
//     }

//     *state = storedState;

//     LOG_PED("PED[KEYSET] loaded state=%u", (unsigned)*state);

//     return ERR_OK;
// }

// static Error_t pedKeySetStorageSave(uint8_t state) {

//     DataDescriptor dsc = DSC_U8_ID(PED_KEYSET_TAG_STATE, state, "0");

//     uint8_t storedState;
//     Error_t ret;

//     if (state != PED_KEYSET_UNAVAILABLE && state != PED_KEYSET_READY &&
//         state != PED_KEYSET_UPDATING) {

//         return ERR_BAD_PARAMETER;
//     }

//     ret = storage()->save(&dsc, 1u, PED_KEYSET_FILE_ADDR);

//     if (ret != ERR_OK) {

//         LOG_PED("PED[KEYSET] storage save failed rc=%d", (int)ret);

//         return ret;
//     }

//     /*
//      * Read back the persisted record.
//      */
//     storedState = PED_KEYSET_UNAVAILABLE;

//     ret = pedKeySetStorageLoad(&storedState);

//     if (ret != ERR_OK || storedState != state) {

//         LOG_PED("PED[KEYSET] readback verification failed");

//         return ERR_NOK;
//     }

//     LOG_PED("PED[KEYSET] saved state=%u", (unsigned)state);

//     return ERR_OK;
// }
