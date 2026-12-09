#include "rkiPnaBootstrap.h"
#include "pspCfg.h"

#if PSP_SELECTED == PSP_PNA

#include "ped/ped.h"
#include "logger.h"

Error_t rkiPnaBootstrapPrepare(void) {

    Ped* device;

    device = ped();

    if (!device || !device->vtable.getMacForKey) {

        LOG_TXN("RKI[PNA] PED unavailable");

        return ERR_NOK;
    }

    /*
     * Pending approved PNA bootstrap provisioning
     * and key identity verification.
     */

    LOG_TXN("RKI[PNA] bootstrap unavailable");

    return ERR_NOT_SUPPORTED;
}

#endif