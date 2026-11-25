#ifndef PASSWORD_MGR_H
#define PASSWORD_MGR_H

#include "passwordProvider.h"

/**
 * @brief Initialize the compile-time selected password provider.
 *
 * Call after system initialization. Repeated calls are harmless.
 * All manager calls must be serialized by the application.
 */
PasswordResult_t passwordMgrInit(void);

/** Release the selected provider. Repeated calls are harmless. */
void passwordMgrDeinit(void);

/** Return true when a provider is registered and ready. */
bool passwordMgrIsReady(void);

/** Retrieve input requirements for the role; config is cleared on failure. */
PasswordResult_t passwordMgrGetInputConfig(PasswordRole_t       role,
                                           PasswordInputConfig* config);

/** Verify a password. Only an explicit success result grants access. */
PasswordResult_t passwordMgrVerify(const PasswordRequest* request);

#endif /* PASSWORD_MGR_H */
