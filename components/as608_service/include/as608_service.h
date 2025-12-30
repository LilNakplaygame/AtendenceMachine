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

    /**
     * @brief Event types for UI feedback during long operations
     */
    typedef enum
    {
        AS608_EVT_WAIT_FINGER,     // Waiting for finger placement
        AS608_EVT_FINGER_DETECTED, // Sensor detected a finger
        AS608_EVT_IMAGE_TAKEN,     // Image captured successfully
        AS608_EVT_REMOVE_FINGER,   // Waiting for finger removal
        AS608_EVT_PROCESSING,      // Processing/Merging data
        AS608_EVT_ENROLL_SUCCESS,  // Enrollment finished
        AS608_EVT_ENROLL_FAIL,     // Enrollment failed
        AS608_EVT_MATCH_FOUND,     // Fingerprint matched
        AS608_EVT_MATCH_FAIL       // Fingerprint not matched
    } as608_event_t;

    /**
     * @brief Callback function prototype for UI events
     */
    typedef void (*as608_event_cb_t)(as608_event_t event, uint16_t data);

    /**
     * @brief Configuration for the service
     * Note: Driver config removed as it's now hardcoded in DEFS
     */
    typedef struct
    {
        as608_event_cb_t event_handler; // Callback for UI updates (can be NULL)
    } as608_service_cb_t;

    typedef struct
    {
        // 1. Cấu hình phần cứng (Để truyền xuống Driver)
        as608_config_t drv_config;

        // 2. Cấu hình Logic (Callback cho UI)
        as608_event_cb_t event_handler;
    } as608_service_config_t;

    esp_err_t as608_service_init(as608_service_config_t *config);

    /**
     * @brief Deinitialize service and driver
     */
    void as608_service_deinit(void);

    /* =========================================================================
     * High-Level Workflows
     * ========================================================================= */

    esp_err_t as608_service_enroll(uint16_t *enrolled_id, uint32_t timeout_ms);
    esp_err_t as608_service_search(as608_finger_data_t *result, uint32_t timeout_ms);
    esp_err_t as608_service_delete_id(uint16_t id);
    esp_err_t as608_service_factory_reset(void);

#ifdef __cplusplus
}
#endif

#endif /* AS608_SERVICE_H */