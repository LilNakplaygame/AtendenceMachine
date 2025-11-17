#ifndef MYPN532_H
#define MYPN532_H

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#ifndef CONFIG_PN532_SCL_PIN
#define CONFIG_PN532_SCL_PIN 22
#endif

#ifndef CONFIG_PN532_SDA_PIN
#define CONFIG_PN532_SDA_PIN 21
#endif

#ifndef CONFIG_PN532_IRQ_PIN
#define CONFIG_PN532_IRQ_PIN 23
#endif

#ifndef CONFIG_PN532_RST_PIN
#define CONFIG_PN532_RST_PIN -1
#endif

#define PN532_TIMEOUT_SHORT_MS 1000
#define PN532_TIMEOUT_MED_MS 3000
#define PN532_TIMEOUT_LONG_MS 7000

#define PN532_ATTENDANCE_TIMEOUT_MS 3000

#define PN532_ENROLL_MAX_RETRIES 5
#define PN532_ENROLL_TIMEOUT_MS 2000
#define PN532_ENROLL_RETRY_DELAY_MS 1000

typedef struct
{
    uint8_t tg;
    uint16_t atqa;
    uint8_t sak;
    uint8_t uid_len;
    uint8_t uid[10];
} mifare_a_info_t;

esp_err_t mypn532_init(void);

bool mypn532_lock(uint32_t timeout_ms);
void mypn532_unlock(void);

esp_err_t mypn532_read_mifare_card(uint8_t *uid, uint8_t *uid_len);

esp_err_t mypn532_read_mifare_card_for_enroll(
    uint8_t *uid,
    uint8_t *uid_len,
    int max_retries,
    uint32_t timeout_per_attempt);

esp_err_t mypn532_authenticate(uint8_t *uid, uint8_t uid_len, uint8_t block_number,
                               uint8_t key_number, uint8_t *key);

esp_err_t mypn532_read_block(uint8_t block_number, uint8_t *data);
esp_err_t mypn532_write_block(uint8_t block_number, uint8_t *data);

esp_err_t mypn532_autopoll_read_mifare1k_uid(uint8_t *uid, uint8_t *uid_len,
                                             uint8_t poll_nr, uint8_t period,
                                             int32_t timeout_ms);

#endif // MYPN532_H