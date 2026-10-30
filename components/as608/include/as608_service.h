/**
 * @file as608_service.h
 * @brief High-level Service Layer for AS608 Fingerprint Workflows
 */

#ifndef AS608_SERVICE_H
#define AS608_SERVICE_H

#include "as608_driver.h"

#ifdef __cplusplus
extern "C"
{
#endif

    typedef struct
    {
        uint16_t id;
        uint16_t score;
    } as608_finger_data_t;

    esp_err_t as608_service_init(as608_config_t *config);
    void as608_service_deinit(void);
    esp_err_t as608_service_scan(uint8_t buffer_id, uint32_t timeout_ms);
    esp_err_t as608_service_enroll(uint16_t *target_id);
    esp_err_t as608_service_search(as608_finger_data_t *result, uint8_t buffer_id, uint16_t limit);
    esp_err_t as608_service_delete_id(uint16_t finger_id, uint16_t count);
    esp_err_t as608_service_delete_all(void);
    esp_err_t as608_get_next_free_id(uint16_t *out_id);
    void as608_service_resume(void);
    esp_err_t as608_service_sleep(void);
    esp_err_t as608_service_wake(void);
    esp_err_t as608_service_extract_template(uint8_t buffer_id, uint8_t *template_data, uint16_t *len);
    esp_err_t as608_service_load_from_flash(uint8_t buffer_id, uint16_t finger_id);
    esp_err_t as608_service_get_template_by_id(uint16_t finger_id, uint8_t *template_data, uint16_t *len);
    esp_err_t as608_service_store_template(uint8_t buffer_id, const uint8_t *template_data, uint16_t len, uint16_t *out_saved_id);
    esp_err_t as608_service_get_char_buffer(uint8_t buffer_id, uint8_t *char_data, uint16_t *len);
    esp_err_t as608_service_restore_template(uint16_t target_id, const uint8_t *template_data, uint16_t len);
    esp_err_t as608_service_verify_template(uint16_t target_id, const uint8_t *original_data, uint16_t len);
    void as608_service_force_wakeup(void);
    esp_err_t as608_service_read_inf_page(as608_info_page_t *out_info);
    esp_err_t as608_service_print_info(void);

#ifdef __cplusplus
}
#endif

#endif