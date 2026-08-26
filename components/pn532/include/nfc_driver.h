#ifndef NFC_DRIVER_H
#define NFC_DRIVER_H

#include "esp_err.h"
#include "nfc_defs.h"
#include "pn532.h"

#ifdef __cplusplus
extern "C"
{
#endif

    typedef struct
    {
        int sda_io_num;   // GPIO cho SDA
        int scl_io_num;   // GPIO cho SCL
        int rst_io_num;   // GPIO cho Reset (hoặc -1 nếu không dùng)
        int irq_io_num;   // GPIO cho IRQ (hoặc -1 nếu không dùng)
        int i2c_port_num; // I2C Port (I2C_NUM_0 hoặc I2C_NUM_1)
    } nfc_driver_config_t;

    esp_err_t nfc_driver_init(nfc_driver_config_t *config);
    /**
     * @brief Đọc thẻ Passive (Thường dùng cho chấm công nhanh)
     */
    esp_err_t nfc_driver_scan_passive(nfc_tag_info_t *out_tag, uint32_t timeout_ms);

    /**
     * @brief Sử dụng lệnh AutoPoll (Hiệu quả cho việc chờ đăng ký thẻ)
     * Hàm này sẽ tự parse dữ liệu Raw từ PN532 thành struct nfc_tag_info_t
     */
    esp_err_t nfc_driver_autopoll(nfc_tag_info_t *out_tag, uint32_t timeout_ms);

    typedef enum
    {
        NFC_KEY_TYPE_A = 0x60, // MIFARE_CMD_AUTH_A
        NFC_KEY_TYPE_B = 0x61  // MIFARE_CMD_AUTH_B
    } nfc_key_type_t;

    typedef struct
    {
        nfc_key_type_t type; // Key A hay Key B
        uint8_t key[6];      // Khóa 6 bytes
    } nfc_auth_info_t;

    esp_err_t nfc_driver_mifare_auth(const nfc_tag_info_t *tag, uint8_t block_num, const nfc_auth_info_t *auth_info);

    typedef struct
    {
        uint8_t bytes[16]; // Bắt buộc đúng 16 bytes theo chuẩn Mifare Classic
    } nfc_block_data_t;

    esp_err_t nfc_driver_read_block(uint8_t block_num, nfc_block_data_t *out_data);
    esp_err_t nfc_driver_write_block(uint8_t block_num, const nfc_block_data_t *in_data);
    esp_err_t nfc_driver_sleep(void);
    esp_err_t nfc_driver_wake(void);
    void nfc_driver_force_wakeup(void);
#ifdef __cplusplus
}
#endif

#endif // NFC_DRIVER_H