#ifndef RKI_PNA_BOOTSTRAP_H_
#define RKI_PNA_BOOTSTRAP_H_

#include "error.h"

/*
 * Verify or establish the PNA bootstrap
 * authentication key inside the PED.
 */
Error_t rkiPnaBootstrapPrepare(void);

#endif