#ifndef MSG_ISO8583_H_
#define MSG_ISO8583_H_

#include "oop.h"
#include <stdint.h>
#include <stdbool.h>
#include <stdint.h>
#include "oscar/dl_iso8583.h"

// Message Standards
#define ISO8583 1

#define MSG_STANDARD     ISO8583
#define MSG_BUFFER_SIZE  1000
#define MSG_FIELDS_CONUT 64
#define MSG_FIELD_SIZE   128

#define ISO_MAX_FIELDS     128
#define ISO_MAX_FIELD_SIZE 256
#define ISO_MAX_BUFFER     1024

/* Existing transport format: two-byte length followed by five-byte TPDU. */
#define ISO_LENGTH_PREFIX_SIZE 2u
#define ISO_TPDU_SIZE 5u
#define ISO_FRAME_HEADER_SIZE (ISO_LENGTH_PREFIX_SIZE + ISO_TPDU_SIZE)

#if MSG_STANDARD == ISO8583

/* ===== Primary Bitmap Fields ===== */

#define ELEMENT_BITMAP_SECONDARY                 1
#define ELEMENT_PAN                              2
#define ELEMENT_PROCESSING_CODE                  3
#define ELEMENT_AMOUNT_TRANSACTION               4
#define ELEMENT_AMOUNT_SETTLEMENT                5
#define ELEMENT_AMOUNT_CARDHOLDER_BILLING        6
#define ELEMENT_TRANSMISSION_DATE_TIME           7
#define ELEMENT_AMOUNT_CARDHOLDER_FEE            8
#define ELEMENT_CONVERSION_RATE_SETTLEMENT       9
#define ELEMENT_CONVERSION_RATE_BILLING          10
#define ELEMENT_STAN                             11
#define ELEMENT_TIME_LOCAL_TRANSACTION           12
#define ELEMENT_DATE_LOCAL_TRANSACTION           13
#define ELEMENT_DATE_EXPIRATION                  14
#define ELEMENT_DATE_SETTLEMENT                  15
#define ELEMENT_DATE_CONVERSION                  16
#define ELEMENT_DATE_CAPTURE                     17
#define ELEMENT_MERCHANT_TYPE                    18
#define ELEMENT_ACQUIRING_COUNTRY_CODE           19
#define ELEMENT_PAN_EXTENDED_COUNTRY_CODE        20
#define ELEMENT_FORWARDING_COUNTRY_CODE          21
#define ELEMENT_POS_ENTRY_MODE                   22
#define ELEMENT_CARD_SEQUENCE_NUMBER             23
#define ELEMENT_NETWORK_INTL_ID                  24
#define ELEMENT_POS_CONDITION_CODE               25
#define ELEMENT_POS_PIN_CAPTURE_CODE             26
#define ELEMENT_AUTH_ID_RESPONSE_LENGTH          27
#define ELEMENT_AMOUNT_TRANSACTION_FEE           28
#define ELEMENT_AMOUNT_SETTLEMENT_FEE            29
#define ELEMENT_AMOUNT_TXN_PROCESSING_FEE        30
#define ELEMENT_AMOUNT_SETTLEMENT_PROCESSING_FEE 31
#define ELEMENT_ACQUIRING_INSTITUTION_ID         32
#define ELEMENT_FORWARDING_INSTITUTION_ID        33
#define ELEMENT_PAN_EXTENDED                     34
#define ELEMENT_TRACK2                           35
#define ELEMENT_TRACK3                           36
#define ELEMENT_RETRIEVAL_REFERENCE_NUMBER       37
#define ELEMENT_AUTH_ID_RESPONSE                 38
#define ELEMENT_RESPONSE_CODE                    39
#define ELEMENT_SERVICE_RESTRICTION_CODE         40
#define ELEMENT_TERMINAL_ID                      41
#define ELEMENT_CARD_ACCEPTOR_ID                 42
#define ELEMENT_CARD_ACCEPTOR_NAME_LOCATION      43
#define ELEMENT_ADDITIONAL_RESPONSE_DATA         44
#define ELEMENT_TRACK1                           45
#define ELEMENT_ADDITIONAL_DATA_ISO              46
#define ELEMENT_ADDITIONAL_DATA_NATIONAL         47
#define ELEMENT_ADDITIONAL_DATA_PRIVATE          48
#define ELEMENT_CURRENCY_CODE_TRANSACTION        49
#define ELEMENT_CURRENCY_CODE_SETTLEMENT         50
#define ELEMENT_CURRENCY_CODE_BILLING            51
#define ELEMENT_PIN_DATA                         52
#define ELEMENT_SECURITY_CONTROL_INFO            53
#define ELEMENT_ADDITIONAL_AMOUNTS               54
#define ELEMENT_ICC_DATA                         55
#define ELEMENT_RESERVED_ISO_56                  56
#define ELEMENT_RESERVED_NATIONAL_57             57
#define ELEMENT_RESERVED_NATIONAL_58             58
#define ELEMENT_RESERVED_NATIONAL_59             59
#define ELEMENT_RESERVED_PRIVATE_60              60
#define ELEMENT_RESERVED_PRIVATE_61              61
#define ELEMENT_RESERVED_PRIVATE_62              62
#define ELEMENT_RESERVED_PRIVATE_63              63
#define ELEMENT_MAC                              64

/* ===== Secondary Bitmap Fields ===== */

#define ELEMENT_BITMAP_TERTIARY                     65
#define ELEMENT_SETTLEMENT_CODE                     66
#define ELEMENT_EXTENDED_PAYMENT_CODE               67
#define ELEMENT_RECEIVING_INSTITUTION_COUNTRY_CODE  68
#define ELEMENT_SETTLEMENT_INSTITUTION_COUNTRY_CODE 69
#define ELEMENT_NETWORK_MANAGEMENT_INFO_CODE        70
#define ELEMENT_MESSAGE_NUMBER                      71
#define ELEMENT_MESSAGE_NUMBER_LAST                 72
#define ELEMENT_DATE_ACTION                         73
#define ELEMENT_CREDITS_NUMBER                      74
#define ELEMENT_CREDITS_REVERSAL_NUMBER             75
#define ELEMENT_DEBITS_NUMBER                       76
#define ELEMENT_DEBITS_REVERSAL_NUMBER              77
#define ELEMENT_TRANSFER_NUMBER                     78
#define ELEMENT_TRANSFER_REVERSAL_NUMBER            79
#define ELEMENT_INQUIRIES_NUMBER                    80
#define ELEMENT_AUTHORIZATION_NUMBER                81
#define ELEMENT_CREDITS_PROCESSING_FEE_AMOUNT       82
#define ELEMENT_CREDITS_TRANSACTION_FEE_AMOUNT      83
#define ELEMENT_DEBITS_PROCESSING_FEE_AMOUNT        84
#define ELEMENT_DEBITS_TRANSACTION_FEE_AMOUNT       85
#define ELEMENT_CREDITS_AMOUNT                      86
#define ELEMENT_CREDITS_REVERSAL_AMOUNT             87
#define ELEMENT_DEBITS_AMOUNT                       88
#define ELEMENT_DEBITS_REVERSAL_AMOUNT              89
#define ELEMENT_ORIGINAL_DATA_ELEMENTS              90
#define ELEMENT_FILE_UPDATE_CODE                    91
#define ELEMENT_FILE_SECURITY_CODE                  92
#define ELEMENT_RESPONSE_INDICATOR                  93
#define ELEMENT_SERVICE_INDICATOR                   94
#define ELEMENT_REPLACEMENT_AMOUNTS                 95
#define ELEMENT_MESSAGE_SECURITY_CODE               96
#define ELEMENT_NET_SETTLEMENT_AMOUNT               97
#define ELEMENT_PAYEE                               98
#define ELEMENT_SETTLEMENT_INSTITUTION_ID_CODE      99
#define ELEMENT_RECEIVING_INSTITUTION_ID_CODE       100
#define ELEMENT_FILE_NAME                           101
#define ELEMENT_ACCOUNT_ID_1                        102
#define ELEMENT_ACCOUNT_ID_2                        103
#define ELEMENT_TRANSACTION_DESCRIPTION             104
#define ELEMENT_RESERVED_ISO_105                    105
#define ELEMENT_RESERVED_ISO_106                    106
#define ELEMENT_RESERVED_ISO_107                    107
#define ELEMENT_RESERVED_ISO_108                    108
#define ELEMENT_RESERVED_ISO_109                    109
#define ELEMENT_RESERVED_ISO_110                    110
#define ELEMENT_RESERVED_ISO_111                    111
#define ELEMENT_RESERVED_NATIONAL_112               112
#define ELEMENT_RESERVED_NATIONAL_113               113
#define ELEMENT_RESERVED_NATIONAL_114               114
#define ELEMENT_RESERVED_NATIONAL_115               115
#define ELEMENT_RESERVED_NATIONAL_116               116
#define ELEMENT_RESERVED_NATIONAL_117               117
#define ELEMENT_RESERVED_NATIONAL_118               118
#define ELEMENT_RESERVED_NATIONAL_119               119
#define ELEMENT_RESERVED_PRIVATE_120                120
#define ELEMENT_RESERVED_PRIVATE_121                121
#define ELEMENT_RESERVED_PRIVATE_122                122
#define ELEMENT_RESERVED_PRIVATE_123                123
#define ELEMENT_RESERVED_PRIVATE_124                124
#define ELEMENT_RESERVED_PRIVATE_125                125
#define ELEMENT_RESERVED_PRIVATE_126                126
#define ELEMENT_RESERVED_PRIVATE_127                127
#define ELEMENT_MAC_2                               128

typedef uint16_t RespCode_t;

/* Field format types */
typedef enum {
    FMT_N,   /* Numeric */
    FMT_AN,  /* Alphanumeric */
    FMT_ANS, /* Alphanumeric Special */
    FMT_B,   /* Binary */
    FMT_Z    /* Track data */
} Isoformat_t;

/* Length types */
typedef enum { LEN_FIXED, LEN_LLVAR, LEN_LLLVAR } IsolenType_t;

/* Field descriptor */
typedef struct {
    uint16_t     field;
    const char*  name;
    Isoformat_t  format;
    IsolenType_t lenType;
    uint16_t     maxLen;
} IsofieldDef_t;

typedef enum {
    ISO_OK = 0,
    ISO_ERR_INPUT,
    ISO_ERR_INVALID_FIELD,
    ISO_ERR_INVALID_FORMAT,
    ISO_ERR_LENGTH_MISMATCH,
    ISO_ERR_BUFFER_TOO_SMALL,
    ISO_ERR_FEILD_TOO_LONG,
    ISO_ERR_PARSE,
    ISO_ERR_PACK,
    ISO_ERR_FIELD_NOT_EXIST
} IsoStatus_t;

typedef struct {
    size_t   packedLen;
    uint16_t nii;
} IsoHeaderData_t;

/* ===== ISO8583 Object ===== */

OOP_CLASS(Iso8583) {

    /* methods */
    OOP_METHOD(void, reset);
    OOP_METHOD(void, init);
    OOP_METHOD(void, destroy);

    OOP_METHOD(IsoStatus_t, setMTI, const char* mti);
    OOP_METHOD(const char*, getMTI);

    /* Data fields only; MTI uses setMTI and the bitmap is generated.
       For setters, invalid input or allocation failure preserves old data. */
    OOP_METHOD(IsoStatus_t, setBin, uint16_t field, const void* data,
               size_t len);
    /* Legacy convenience API: data must be a valid NUL-terminated string. */
    OOP_METHOD(IsoStatus_t, setStr, uint16_t field, const void* data);
    /* Preferred for arrays: capacity is the actual readable source span. */
    OOP_METHOD(IsoStatus_t, setStrBounded, uint16_t field, const void* data,
               size_t capacity);

    /* len is writable capacity on input, copied byte count on success,
       zero on failure. No string terminator is appended. */
    OOP_METHOD(IsoStatus_t, getBin, uint16_t field, void* out, size_t* len);
    /* Capacity includes the NUL terminator. On error with valid nonzero
       capacity, out is an empty string. Reject fields containing NUL data.
       Getter output spans and length metadata must not alias stored fields. */
    OOP_METHOD(IsoStatus_t, getStr, uint16_t field, void* out, size_t capacity);

    /* Pack into a writable buffer of known capacity. On error, *outlen is 0.
       The destination must not overlap stored field data. */
    OOP_METHOD(IsoStatus_t, pack, uint8_t* data, size_t capacity, size_t* outlen);
    /* Parse exactly one complete length-prefixed TPDU frame. Reset message
       state on every attempt; leave it empty on error. Input must not
       overlap the object or any of its owned field data. */
    OOP_METHOD(IsoStatus_t, parse, const uint8_t* data, size_t len);
    /* Add the transport header to a complete ISO payload. packedLen is
       payload size on input, frame size on success, zero on failure.
       Payload and destination may overlap. Metadata must be independent. */
    OOP_METHOD(IsoStatus_t, addHeader, uint8_t* buffer, size_t capacity,
               const uint8_t* packedData, size_t* packedLen,
               const IsoHeaderData_t* hd);
    /* Pack directly into the final frame; no temporary packing buffer.
       Preserves ISO_MAX_BUFFER as the application payload limit.
       On error, *outlen is zero; the destination may contain partial data.
       Destination must not overlap stored fields or the length/header metadata. */
    OOP_METHOD(IsoStatus_t, packFrame, uint8_t* buffer, size_t capacity,
               size_t* outlen, const IsoHeaderData_t* hd);

    /* state */
    char mti[5];

    DL_ISO8583_MSG     msg;
    DL_ISO8583_HANDLER handler;
};

/* Borrowed singleton; do not free. destroy/reset release message fields. */
Iso8583* iso8583(void);

#define ISO_RESET()                   iso8583()->reset()
#define ISO_SET_MTI(MTI)              iso8583()->setMTI(MTI)
#define ISO_GET_MTI()                 iso8583()->getMTI()
#define ISO_SET_STR(FIELD, DATA)      iso8583()->setStr(FIELD, DATA)
#define ISO_SET_BIN(FIELD, DATA, LEN) iso8583()->setBin(FIELD, DATA, LEN)
#define ISO_GET_STR(FIELD, DATA, CAPACITY) iso8583()->getStr(FIELD, DATA, CAPACITY)
#define ISO_SET_STR_BOUNDED(FIELD, DATA, CAPACITY) iso8583()->setStrBounded(FIELD, DATA, CAPACITY)
#define ISO_GET_BIN(FIELD, DATA, LEN) iso8583()->getBin(FIELD, DATA, LEN)
#define ISO_PACK(DATA, CAPACITY, LEN) iso8583()->pack(DATA, CAPACITY, LEN)
#define ISO_PARSE(DATA, LEN)          iso8583()->parse(DATA, LEN)

#endif

#endif