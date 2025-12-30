#ifndef NFC_DEFS_H
#define NFC_DEFS_H

#include <stdint.h>
#include <stdbool.h>
#include "driver/i2c.h" // Thêm thư viện này để dùng macro I2C_NUM_0

#ifdef __cplusplus
extern "C"
{
#endif

    typedef struct
    {
        uint8_t uid[10]; // Hỗ trợ UID 4, 7, 10 bytes
        uint8_t uid_len;
        uint8_t sak;   // Select Acknowledge
        uint16_t atqa; // Answer To Request
        uint8_t tg;    // Target Logical Number
    } nfc_tag_info_t;

#define MIFARE_1K_SAK 0x08

#ifdef __cplusplus
}
#endif

#endif // NFC_DEFS_H