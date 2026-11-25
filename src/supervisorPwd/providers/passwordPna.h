#ifndef PASSWORD_PNA_H
#define PASSWORD_PNA_H

#include "../passwordProvider.h"

/**
 * @brief Construct the PNA password provider.
 *
 * Internal API used only by passwordMgr. The PNA provider is stateless
 * and requires no allocation or separate initialization.
 * A failed constructor must leave no resources allocated.
 */
PasswordResult_t passwordPnaConstruct(PasswordProvider* provider);

#endif /* PASSWORD_PNA_H */
