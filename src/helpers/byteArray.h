#ifndef BYTE_ARRAY_H_
#define BYTE_ARRAY_H_

#include "oop.h"
#include <stdint.h>
#include <stddef.h>
#include <string.h>

OOP_CLASS(ByteArray) {
    uint8_t* data;
    uint32_t len;
    uint32_t capacity;
};

/* Heap allocation. Init requires a fresh or previously destroyed object.
   Destroy is for heap-owned arrays only, never stack arrays or borrowed data.
   On init failure the object is empty; destroying an empty object is safe. */
int8_t byteArrayInit(ByteArray* ba, size_t size);
int8_t byteArrayDestroy(ByteArray* ba);

/* Stack storage: size must be positive, fit uint32_t, and fit available stack.
   Evaluate the size expression only in the array declaration. */
#define ByteArray(name, size)                                                  \
    uint8_t data_##name[size];                                                 \
    memset(data_##name, 0, sizeof(data_##name));                                \
    ByteArray name;                                                            \
    name.data     = data_##name;                                               \
    name.len      = 0u;                                                        \
    name.capacity = (uint32_t)sizeof(data_##name);

#endif