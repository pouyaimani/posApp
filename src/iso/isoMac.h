#ifndef ISO_MAC_H_
#define ISO_MAC_H_

#include "iso8583.h"
#include "byteArray.h"
#include "ped/ped.h"
#include "error.h"

#define ISO_MAC_WIRE_LEN 8u

typedef enum {
    ISO_MAC_RX_DISABLED = 0,
    ISO_MAC_RX_IF_PRESENT,
    ISO_MAC_RX_REQUIRED
} IsoMacRxPolicy;

typedef struct {
    PedKeyRole_t txRole;
    PedKeyRole_t rxRole;

    IsoMacRxPolicy rxPolicy;

} IsoMacPolicy;

Error_t isoMacPrepare(uint16_t field);

Error_t isoMacSign(ByteArray* frame, PedKeyRole_t role);

Error_t isoMacVerify(const ByteArray* frame, PedKeyRole_t role,
                     IsoMacRxPolicy policy);

#endif