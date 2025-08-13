#include "conversion.h"
#include <stdlib.h>

uint8_t* uint16_to_bytes(uint16_t n)
{
    uint8_t* bytes = malloc(sizeof(n));
    bytes[0] = (n >> 8) & 0xFF;
    bytes[1] = n & 0xFF;
    return bytes;
}

uint8_t* uint32_to_bytes(uint32_t n)
{
    size_t n_size = sizeof(n);
    uint8_t* bytes = malloc(n_size);
    for (size_t i = 0; i < sizeof(n_size); i++) {
        unsigned int bit_to_shift = (n_size - 1 - i) * 8;
        bytes[i] = (n >> bit_to_shift) & 0xFF;
    }
    return bytes;
}