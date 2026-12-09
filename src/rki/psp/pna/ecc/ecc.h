#ifndef ECC_H_
#define ECC_H_

#define SECP256K1_P                                                            \
    "FFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFEFFFFFC2F"
#define SECP256K1_N                                                            \
    "FFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFEBAAEDCE6AF48A03BBFD25E8CD0364141"
#define SECP256K1_GX                                                           \
    "79BE667EF9DCBBAC55A06295CE870B07029BFCDB2DCE28D959F2815B16F81798"
#define SECP256K1_GY                                                           \
    "483ADA7726A3C4655DA4FBFC0E1108A8FD17B448A68554199C47D08FFB10D4B8"

/* This macro defines the word size in bytes of the array that constitues the
 * big-number data structure. */
#ifndef WORD_SIZE
#define WORD_SIZE 4 // 2 test_123
#endif

/* Size of big-numbers in bytes */
#define BN_ARRAY_SIZE (64 / WORD_SIZE)

/* Here comes the compile-time specialization for how large the underlying array
 * size should be. */
/* The choices are 1, 2 and 4 bytes in size with uint32, uint64 for
 * WORD_SIZE==4, as temporary. */
#ifndef WORD_SIZE
// #error Must define WORD_SIZE to be 1, 2, 4
#elif (WORD_SIZE == 1)
/* Data type of array in structure */
#define DTYPE              uint8_t
/* bitmask for getting MSB */
#define DTYPE_MSB          ((DTYPE_TMP)(0x80))
/* Data-type larger than DTYPE, for holding intermediate results of calculations
 */
#define DTYPE_TMP          uint32_t
/* sprintf format string */
#define SPRINTF_FORMAT_STR "%.02x"
#define SSCANF_FORMAT_STR  "%2hhx"
/* Max value of integer type */
#define MAX_VAL            ((DTYPE_TMP)0xFF)
#elif (WORD_SIZE == 2)
#define DTYPE              uint16_t
#define DTYPE_TMP          uint32_t
#define DTYPE_MSB          ((DTYPE_TMP)(0x8000))
#define SPRINTF_FORMAT_STR "%.04x"
#define SSCANF_FORMAT_STR  "%4hx"
#define MAX_VAL            ((DTYPE_TMP)0xFFFF)
#elif (WORD_SIZE == 4)
#define DTYPE              uint32_t
#define DTYPE_TMP          uint64_t
#define DTYPE_MSB          ((DTYPE_TMP)(0x80000000))
#define SPRINTF_FORMAT_STR "%.08x"
#define SSCANF_FORMAT_STR  "%8x"
#define MAX_VAL            ((DTYPE_TMP)0xFFFFFFFF)
#endif
#ifndef DTYPE
// #error DTYPE must be defined to uint8_t, uint16_t uint32_t or whatever
#endif

/* Size of big-numbers in bytes */
#define BN_ARRAY_SIZE (64 / WORD_SIZE)

typedef struct bn {
    DTYPE array[BN_ARRAY_SIZE];
    int   sign;
} bn;

typedef struct ST_ECCPoint {
    bn X;
    bn Y;
} ECCPoint;

#endif