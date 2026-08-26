#ifndef NFC_SERVICE_H
#define NFC_SERVICE_H

#include "nfc_defs.h"
#include "esp_err.h"
#include "nfc_driver.h"

#ifdef __cplusplus
extern "C"
{
#endif

    /**
     * @brief Vòng lặp chờ quẹt thẻ để đăng ký (Enroll)
     * Logic: Quét liên tục trong thời gian timeout, chỉ chấp nhận thẻ Mifare 1K
     * * @param out_tag: Struct chứa thông tin thẻ đọc được
     * @param timeout_total_ms: Tổng thời gian chờ (ví dụ 10000ms)
     * @return ESP_OK nếu thành công, ESP_ERR_TIMEOUT nếu hết giờ
     */
    esp_err_t nfc_service_init(nfc_driver_config_t *config);

    esp_err_t nfc_service_check_card(nfc_tag_info_t *out_tag, uint32_t timeout_ms);

    /**
     * @brief Wrapper đơn giản để xác thực và đọc thẻ trong 1 bước (cho chấm công)
     */
    esp_err_t nfc_service_verify_and_read(nfc_tag_info_t *tag, uint8_t block, uint8_t *key, uint8_t *out_data);
    esp_err_t nfc_service_sleep(void);
    esp_err_t nfc_service_wake(void);
    void nfc_service_force_wakeup(void);
#ifdef __cplusplus
}
#endif

#endif // NFC_SERVICE_H