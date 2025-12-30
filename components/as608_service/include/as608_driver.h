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

    typedef struct
    {
        uint16_t id;    // Fingerprint ID
        uint16_t score; // Confidence score
    } as608_finger_data_t;

    /* =========================================================================
     * Core Functions
     * ========================================================================= */

    /**
     * @brief Initialize the AS608 driver using config in as608_defs.h
     * @return esp_err_t ESP_OK on success
     */
    esp_err_t as608_init(as608_config_t *config);

    /**
     * @brief Clean up resources
     */
    void as608_deinit(void);

    /* =========================================================================
     * High-Level Operations
     * ========================================================================= */
    esp_err_t as608_enroll_finger(uint16_t target_id, uint32_t timeout_ms);
    esp_err_t as608_search_finger(as608_finger_data_t *result, uint32_t timeout_ms);
    esp_err_t as608_delete_id(uint16_t finger_id);
    esp_err_t as608_delete_all(void);
    esp_err_t as608_get_template_count(uint16_t *count);
    esp_err_t as608_get_next_free_id(uint16_t *id);

#ifdef __cplusplus
}
#endif

#endif /* AS608_DRIVER_H */