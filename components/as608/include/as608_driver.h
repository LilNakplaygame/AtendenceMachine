/**
 * @file as608_driver.h
 * @brief High-level driver for AS608/R307 (Simplified)
 */

#ifndef AS608_DRIVER_H
#define AS608_DRIVER_H

#include "esp_err.h"
#include "as608_defs.h"

#ifdef __cplusplus
extern "C"
{
#endif

    typedef struct
    {
        uart_port_t uart_port; // VD: UART_NUM_2
        int tx_pin;            // VD: GPIO 17
        int rx_pin;            // VD: GPIO 16
        int irq_pin;           // VD: GPIO 5 (Chân WAK/IRQ)
        int baud_rate;         // VD: 57600
    } as608_config_t;

    esp_err_t as608_driver_init(as608_config_t *config);
    void as608_driver_deinit(void);
    esp_err_t as608_wait_for_touch(uint32_t timeout_ms);
    void as608_resume_irq(void);
    esp_err_t cmd_sleep(void);
    esp_err_t cmd_wake_up(void);
    esp_err_t cmd_get_image(void);
    esp_err_t cmd_img_to_tz(uint8_t buffer_id);
    esp_err_t cmd_reg_model(void);
    esp_err_t cmd_store(uint8_t buffer_id, uint16_t page_id);
    esp_err_t cmd_search(uint8_t buffer_id, uint16_t start, uint16_t count, uint16_t *id, uint16_t *score);
    esp_err_t cmd_delete(uint16_t page_id, uint16_t count);
    esp_err_t cmd_read_index_table(uint8_t page, uint8_t *out_table);
    esp_err_t cmd_empty(void);
    esp_err_t cmd_up_char(uint8_t buffer_id, uint8_t *out_data, uint16_t *out_len);
    esp_err_t cmd_down_char(uint8_t buffer_id, const uint8_t *in_data, uint16_t len);
    esp_err_t cmd_load_char(uint8_t buffer_id, uint16_t page_id);
    esp_err_t cmd_set_baudrate(uint8_t multiplier);
    void as608_driver_force_wakeup(void);

#ifdef __cplusplus
}
#endif

#endif