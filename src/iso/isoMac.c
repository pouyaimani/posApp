#include "isoMac.h"
#include "utility/utility.h"
#include "logger.h"
#include <string.h>

static Error_t getPayload(const ByteArray* frame, const uint8_t** payload,
                          size_t* payloadLen) {

    size_t len;
    size_t declaredLen;

    if (!frame || !frame->data || !payload || !payloadLen) {

        LOG_ISO("ISO[MAC] invalid frame arguments");
        return ERR_BAD_PARAMETER;
    }

    *payload    = NULL;
    *payloadLen = 0u;

    len = (size_t)frame->len;

    if ((uint32_t)len != frame->len || frame->len > frame->capacity ||
        len <= ISO_FRAME_HEADER_LEN + ISO_MAC_WIRE_LEN) {

        LOG_ISO("ISO[MAC] invalid frame length");
        return ERR_NOK;
    }

    declaredLen = ((size_t)frame->data[0] << 8u) | (size_t)frame->data[1];

    if (declaredLen != len - ISO_LENGTH_HEADER_LEN) {

        LOG_ISO("ISO[MAC] frame length mismatch");
        return ERR_NOK;
    }

    *payload = frame->data + ISO_FRAME_HEADER_LEN;

    *payloadLen = len - ISO_FRAME_HEADER_LEN;

    return ERR_OK;
}

static Error_t calculateMac(PedKeyRole_t role, const uint8_t* data, size_t len,
                            uint8_t* out) {

    Ped*              device;
    PedErr_t          ret;
    uint8_t           rawMac[PED_MAC_LEN]             = {0};
    uint8_t           asciiMac[ISO_MAC_WIRE_LEN + 1u] = {0};
    volatile uint8_t* p;
    size_t            i;
    Error_t           result = ERR_NOK;

    if (!data || !out || len == 0u)
        return ERR_BAD_PARAMETER;

    device = ped();

    if (!device || !device->vtable.getMacForKey) {

        LOG_ISO("ISO[MAC] PED unavailable");
        return ERR_NOK;
    }

    LOG_ISO("ISO[MAC] calculate role=%d len=%lu", (int)role,
            (unsigned long)len);

    ret = OOP_CALL(device, getMacForKey, role, PED_MAC_ALG_X919, data, len,
                   rawMac, sizeof(rawMac));

    if (ret != PED_ERR_OK) {

        LOG_ISO("ISO[MAC] PED failed rc=%d", (int)ret);

        goto cleanup;
    }

    /*
     * Preserve the existing switch MAC format.
     */
    bytesToHex(rawMac, 4u, asciiMac, sizeof(asciiMac));

    memcpy(out, asciiMac, ISO_MAC_WIRE_LEN);

    result = ERR_OK;

cleanup:

    p = rawMac;

    for (i = 0u; i < sizeof(rawMac); ++i)
        p[i] = 0u;

    p = asciiMac;

    for (i = 0u; i < sizeof(asciiMac); ++i)
        p[i] = 0u;

    LOG_ISO("ISO[MAC] calculate result=%d", (int)result);

    return result;
}

static Error_t validateMacPosition(uint16_t field) {

    Iso8583* iso;
    uint16_t i;

    if (field != ELEMENT_MAC && field != ELEMENT_MAC_2) {

        LOG_ISO("ISO[MAC] invalid field=%u", (unsigned)field);

        return ERR_BAD_PARAMETER;
    }

    iso = iso8583();

    if (!iso)
        return ERR_NOK;

    for (i = field + 1u; i <= ISO_MAX_FIELDS; ++i) {

        if (DL_ISO8583_MSG_HaveField(i, &iso->msg)) {

            LOG_ISO("ISO[MAC] field=%u exists "
                    "after MAC field=%u",
                    (unsigned)i, (unsigned)field);

            return ERR_NOK;
        }
    }

    return ERR_OK;
}

Error_t isoMacPrepare(uint16_t field) {

    Iso8583*    iso;
    IsoStatus_t ret;

    if (validateMacPosition(field) != ERR_OK)
        return ERR_NOK;

    iso = iso8583();

    /*
     * Reject MAC fields inserted by another builder.
     */
    if (DL_ISO8583_MSG_HaveField(ELEMENT_MAC, &iso->msg) ||

        DL_ISO8583_MSG_HaveField(ELEMENT_MAC_2, &iso->msg)) {

        LOG_ISO("ISO[MAC] MAC already present");

        return ERR_NOK;
    }

    ret = iso->setBin(field, "00000000", ISO_MAC_WIRE_LEN);

    if (ret != ISO_OK) {

        LOG_ISO("ISO[MAC] placeholder failed rc=%d", (int)ret);

        return ERR_NOK;
    }

    LOG_ISO("ISO[MAC] placeholder field=%u", (unsigned)field);

    return ERR_OK;
}

Error_t isoMacSign(ByteArray* frame, PedKeyRole_t role) {

    const uint8_t* payload;
    size_t         payloadLen;
    uint8_t        mac[ISO_MAC_WIRE_LEN];
    uint8_t*       destination;
    Error_t        ret;

    ret = getPayload(frame, &payload, &payloadLen);

    if (ret != ERR_OK)
        return ret;

    destination = frame->data + frame->len - ISO_MAC_WIRE_LEN;

    /*
     * Confirm the placeholder is located at the
     * end of the actual serialized frame.
     */
    if (memcmp(destination, "00000000", ISO_MAC_WIRE_LEN) != 0) {

        LOG_ISO("ISO[MAC] placeholder position invalid");

        return ERR_NOK;
    }

    ret = calculateMac(role, payload, payloadLen - ISO_MAC_WIRE_LEN, mac);

    if (ret != ERR_OK)
        return ret;

    memcpy(destination, mac, ISO_MAC_WIRE_LEN);

    LOG_ISO("ISO[MAC] request signed role=%d", (int)role);

    return ERR_OK;
}

Error_t isoMacVerify(const ByteArray* frame, PedKeyRole_t role,
                     IsoMacRxPolicy policy) {

    Iso8583* iso;
    uint16_t field;
    bool     has64;
    bool     has128;

    const uint8_t* payload;
    const uint8_t* wireMac;
    size_t         payloadLen;

    uint8_t receivedMac[ISO_MAC_WIRE_LEN];
    uint8_t expectedMac[ISO_MAC_WIRE_LEN];

    size_t      macLen;
    size_t      i;
    uint8_t     difference;
    IsoStatus_t ret;

    if (policy == ISO_MAC_RX_DISABLED) {

        LOG_ISO("ISO[MAC] verification disabled");

        return ERR_OK;
    }

    if (policy != ISO_MAC_RX_REQUIRED && policy != ISO_MAC_RX_IF_PRESENT) {

        return ERR_BAD_PARAMETER;
    }

    iso = iso8583();

    if (!iso)
        return ERR_NOK;

    has64 = DL_ISO8583_MSG_HaveField(ELEMENT_MAC, &iso->msg) == 1;

    has128 = DL_ISO8583_MSG_HaveField(ELEMENT_MAC_2, &iso->msg) == 1;

    /*
     * Our host profile supports one final MAC field.
     */
    if (has64 && has128) {

        LOG_ISO("ISO[MAC] multiple MAC fields");

        return ERR_NOK;
    }

    if (!has64 && !has128) {

        LOG_ISO("ISO[MAC] response MAC missing "
                "policy=%d",
                (int)policy);

        return policy == ISO_MAC_RX_IF_PRESENT ? ERR_OK : ERR_NOK;
    }

    field = has128 ? ELEMENT_MAC_2 : ELEMENT_MAC;

    if (validateMacPosition(field) != ERR_OK)
        return ERR_NOK;

    macLen = sizeof(receivedMac);

    ret = iso->getBin(field, receivedMac, &macLen);

    if (ret != ISO_OK || macLen != ISO_MAC_WIRE_LEN) {

        LOG_ISO("ISO[MAC] invalid field length "
                "field=%u rc=%d len=%lu",
                (unsigned)field, (int)ret, (unsigned long)macLen);

        return ERR_NOK;
    }

    if (getPayload(frame, &payload, &payloadLen) != ERR_OK) {

        return ERR_NOK;
    }

    wireMac = payload + payloadLen - ISO_MAC_WIRE_LEN;

    /*
     * Ensure the extracted field corresponds to
     * the final eight bytes of the received frame.
     */
    if (memcmp(wireMac, receivedMac, ISO_MAC_WIRE_LEN) != 0) {

        LOG_ISO("ISO[MAC] wire format mismatch");

        return ERR_NOK;
    }

    if (calculateMac(role, payload, payloadLen - ISO_MAC_WIRE_LEN,
                     expectedMac) != ERR_OK) {

        return ERR_NOK;
    }

    /*
     * Compare all bytes without an early exit.
     */
    difference = 0u;

    for (i = 0u; i < ISO_MAC_WIRE_LEN; ++i) {

        difference |= receivedMac[i] ^ expectedMac[i];
    }

    if (difference != 0u) {

        LOG_ISO("ISO[MAC] verification failed "
                "field=%u role=%d",
                (unsigned)field, (int)role);

        return ERR_NOK;
    }

    LOG_ISO("ISO[MAC] verification successful "
            "field=%u role=%d",
            (unsigned)field, (int)role);

    return ERR_OK;
}