#include "app_logic.h"
#include "as608.h"
#include "http_client.h"
#include "cJSON.h"
#include "esp_log.h"
#include "time_sync.h"
#include "gpio.h"
#include "littlefs_logger.h"
#include "mywifi.h"
#include "driver/uart.h"
#include "http_server.h"
#include "mdns_helper.h"
#include "nvs_flash.h"
#include "mywifi.h"

#define MAX_ENROLL_RETRY 3
#define ENROLL_WAIT_IRQ_MS 5000
#define HTTP_POST_INTERVAL 5000
#define HTTP_BUFFER_MAX 20
#define WIFI_SLEEP_TIMEOUT_MS 900000 // 15 minutes (900 seconds) timeout to sleep WiFi
#define DAILY_SYNC_HOUR 23           // Daily sync at 23:30 (11:30 PM) - for log sync only
#define DAILY_SYNC_MINUTE 30
#define DAILY_WAKE_HOUR 5 // Daily wake at 5:00 AM for NTP sync
#define DAILY_WAKE_MINUTE 0

static const char *TAG = "APP_LOGIC";

static app_context_t app_ctx;
static TickType_t g_last_wifi_activity = 0;

// Function declarations
static void daily_sync_timer_task(void *param);
static void sync_operation_task(void *param);
static void finger_task(void *param);
static void http_post_task(void *param);
static void gpio_task(void *param);
static void wifi_management_task(void *param);

static esp_err_t create_attendance_json(uint16_t finger_id, const char *type, char *json_buffer, size_t buffer_size);

static time_t get_synchronized_time(void)
{
    // Always use ESP32 RTC time (updated daily via NTP at 5 AM)
    time_t current_time;
    time(&current_time);

    ESP_LOGD(TAG, "Using ESP32 RTC time: %lld", (long long)current_time);
    return current_time;
}

// New helper function to perform complete sync operation
static esp_err_t perform_full_sync_operation(void)
{
    ESP_LOGI(TAG, "Starting full sync operation: WiFi wake + NTP sync + Log sync");

    // Step 1: Wait for WiFi connection with retry
    bool has_internet = false;
    int wifi_retry = 0;
    const int max_wifi_retries = 12; // 12 retries = 60 seconds total

    while (!has_internet && wifi_retry < max_wifi_retries)
    {
        has_internet = is_internet_connected();
        if (!has_internet)
        {
            ESP_LOGI(TAG, "WiFi not ready, waiting... (attempt %d/%d)", wifi_retry + 1, max_wifi_retries);
            vTaskDelay(pdMS_TO_TICKS(5000)); // Wait 5 seconds
            wifi_retry++;
        }
        else
        {
            ESP_LOGI(TAG, "WiFi connected successfully");
            break;
        }
    }

    if (!has_internet)
    {
        ESP_LOGW(TAG, "WiFi connection failed after %d seconds", max_wifi_retries * 5);
        return ESP_FAIL;
    }

    // Step 2: Sync time with NTP → Update ESP32 RTC
    ESP_LOGI(TAG, "Synchronizing RTC with NTP server");

    // Force NTP sync by reinitializing time sync
    time_sync_init();

    // Wait for sync to complete
    vTaskDelay(pdMS_TO_TICKS(5000)); // 5 seconds for NTP sync

    if (time_sync_is_synchronized())
    {
        time_t current_time = time_sync_get_current_time();
        ESP_LOGI(TAG, "NTP time synchronized successfully");

        // Update system time (which updates ESP32 RTC)
        struct timeval tv;
        tv.tv_sec = current_time;
        tv.tv_usec = 0;
        settimeofday(&tv, NULL);
        ESP_LOGI(TAG, "ESP32 RTC updated with NTP time");
    }
    else
    {
        ESP_LOGW(TAG, "NTP sync failed - continuing with existing RTC time");
    }

    // Step 3: Sync all logs from LittleFS to GAS
    ESP_LOGI(TAG, "Starting log synchronization to GAS");

    uint32_t log_count = 0;
    littlefs_logger_get_count(&log_count);
    ESP_LOGI(TAG, "Found %lu logs in LittleFS to sync", log_count);

    if (log_count > 0)
    {
        char logs_json[4096] = {0};
        esp_err_t read_result = littlefs_read_all_logs(logs_json, sizeof(logs_json));
        if (read_result == ESP_OK && strlen(logs_json) > 0)
        {
            // Initialize HTTP client and post logs
            esp_err_t init_result = http_client_init(HTTP_CLIENT_URL, HTTP_CLIENT_TIMEOUT);
            if (init_result == ESP_OK)
            {
                esp_err_t post_result = http_client_post(logs_json);
                if (post_result == ESP_OK)
                {
                    ESP_LOGI(TAG, "All logs sent to GAS successfully - clearing LittleFS");
                    littlefs_logger_clear_all();
                }
                else
                {
                    ESP_LOGW(TAG, "Failed to send logs to GAS - keeping in LittleFS for retry");
                }
                http_client_cleanup();
            }
            else
            {
                ESP_LOGW(TAG, "HTTP client init failed - keeping logs in LittleFS");
            }
        }
        else
        {
            ESP_LOGW(TAG, "Failed to read logs from LittleFS");
        }
    }
    else
    {
        ESP_LOGI(TAG, "No logs to sync");
    }

    ESP_LOGI(TAG, "Full sync operation completed successfully");
    return ESP_OK;
}

static void daily_sync_timer_task(void *param)
{
    bool sync_completed_today = false;
    int last_sync_day = -1; // Track which day we last synced

    while (1)
    {
        // Get time from ESP32 RTC (not NTP during normal operation)
        time_t now = get_synchronized_time();
        struct tm timeinfo;
        localtime_r(&now, &timeinfo);

        // Reset sync flag if it's a new day
        if (timeinfo.tm_mday != last_sync_day)
        {
            sync_completed_today = false;
            last_sync_day = timeinfo.tm_mday;
            ESP_LOGD(TAG, "New day detected - resetting sync flag");
        }

        // Check if it's within 5:00-5:30 AM window and we haven't synced today
        if (!sync_completed_today &&
            timeinfo.tm_hour == DAILY_WAKE_HOUR &&
            timeinfo.tm_min >= DAILY_WAKE_MINUTE &&
            timeinfo.tm_min <= DAILY_WAKE_MINUTE + 30)
        {
            ESP_LOGI(TAG, "Daily 5:00-5:30 AM wake window - triggering sync operation");

            // Trigger event instead of direct call
            xEventGroupSetBits(app_ctx.events, BIT_WIFI_WAKE_SYNC);

            sync_completed_today = true;
            ESP_LOGI(TAG, "Daily sync triggered");

            // Wait 2 minutes to avoid multiple triggers within the window
            vTaskDelay(pdMS_TO_TICKS(120000)); // 2 minutes
        }

        // Adaptive check interval based on time
        if (timeinfo.tm_hour == DAILY_WAKE_HOUR &&
            timeinfo.tm_min >= DAILY_WAKE_MINUTE - 1 &&
            timeinfo.tm_min <= DAILY_WAKE_MINUTE + 31)
        {
            // During wake window (4:59-5:31 AM) - check every 30 seconds for precision
            ESP_LOGD(TAG, "In wake window - checking every 30 seconds");
            vTaskDelay(pdMS_TO_TICKS(30000));
        }
        else
        {
            // Normal time - check every 5 minutes to save CPU
            ESP_LOGD(TAG, "Normal time - checking every 5 minutes");
            vTaskDelay(pdMS_TO_TICKS(300000)); // 5 minutes
        }
    }
}

static void sync_operation_task(void *param)
{
    while (1)
    {
        EventBits_t bits = xEventGroupWaitBits(app_ctx.events,
                                               BIT_WIFI_WAKE_SYNC,
                                               pdTRUE,
                                               pdFALSE,
                                               portMAX_DELAY);

        if (bits & BIT_WIFI_WAKE_SYNC)
        {
            ESP_LOGI(TAG, "Sync operation triggered - starting full sync");

            // Mark WiFi activity and wake WiFi
            g_last_wifi_activity = xTaskGetTickCount();
            ESP_LOGI(TAG, "Waking WiFi for sync operation");
            wifi_wake_up();
            vTaskDelay(pdMS_TO_TICKS(3000)); // Wait for WiFi to stabilize

            // Perform full sync operation
            esp_err_t sync_result = perform_full_sync_operation();

            if (sync_result == ESP_OK)
            {
                ESP_LOGI(TAG, "Sync operation completed successfully");
            }
            else
            {
                ESP_LOGW(TAG, "Sync operation failed");
            }
        }
    }
}

static void wifi_management_task(void *param)
{
    bool wifi_sleeping = false;
    g_last_wifi_activity = xTaskGetTickCount();

    while (1)
    {
        vTaskDelay(pdMS_TO_TICKS(30000));

        TickType_t current_time = xTaskGetTickCount();
        TickType_t time_since_last_activity = current_time - g_last_wifi_activity;

        // Remove BIT_WIFI_WAKE_SYNC handling - now handled by sync_operation_task

        // Sleep WiFi after 15 minutes of inactivity
        if (!wifi_sleeping && time_since_last_activity > pdMS_TO_TICKS(WIFI_SLEEP_TIMEOUT_MS))
        {
            ESP_LOGI(TAG, "WiFi inactive for 15 minutes - putting WiFi to sleep");
            wifi_enter_sleep_mode();
            wifi_sleeping = true;
            ESP_LOGI(TAG, "WiFi sleeping - will wake at 5 AM or manual button");
        }

        // Debug status every 5 minutes
        static int debug_counter = 0;
        debug_counter++;
        if (debug_counter >= 10) // 10 * 30s = 5 minutes
        {
            ESP_LOGI(TAG, "WiFi Status: %s, Time since activity: %lu seconds",
                     wifi_sleeping ? "SLEEPING" : "ACTIVE",
                     (unsigned long)(time_since_last_activity / (1000 / portTICK_PERIOD_MS)));
            debug_counter = 0;
        }
    }
}

static void finger_task(void *param)
{
    finger_state_t state = STATE_SEARCH;
    esp_err_t ret;
    uint16_t enroll_finger_id = 0;
    int enroll_step = 0;
    int enroll_retry_count = 0;

    while (1)
    {
        EventBits_t bits = xEventGroupWaitBits(app_ctx.events,
                                               BIT_ENROLL | BIT_EMPTY | BIT_IRQ_AS608,
                                               pdTRUE, pdFALSE, portMAX_DELAY);

        if (bits & BIT_ENROLL)
        {
            state = STATE_ENROLL;
            enroll_step = 0;
            enroll_retry_count = 0;
            ESP_LOGI(TAG, "Starting enrollment process");
        }

        if (bits & BIT_EMPTY)
        {
            ESP_LOGI(TAG, "Emptying fingerprint database");
            ret = as608_do_empty();
            if (ret == ESP_OK)
            {
                ESP_LOGI(TAG, "Fingerprint database cleared successfully");
                // Also clear local logs
                littlefs_logger_clear_all();
                ESP_LOGI(TAG, "Local logs cleared");
            }
            else
            {
                ESP_LOGE(TAG, "Failed to clear fingerprint database");
            }
            continue;
        }

        if (bits & BIT_IRQ_AS608)
        {
            switch (state)
            {
            case STATE_SEARCH:
            {
                finger_data_t tmp;
                ret = as608_do_search(&tmp);
                if (ret == ESP_OK)
                {
                    ESP_LOGI(TAG, "Fingerprint found - ID: %d, confidence: %d", tmp.id, tmp.score);

                    // Create JSON with "search" type
                    char attendance_json[512] = {0};
                    esp_err_t json_result = create_attendance_json(tmp.id, "search", attendance_json, sizeof(attendance_json));

                    if (json_result == ESP_OK)
                    {
                        // Log to LittleFS with synchronized timestamp
                        time_t synced_time = get_synchronized_time();
                        esp_err_t log_result = littlefs_logger_add_entry(tmp.id, synced_time);
                        if (log_result == ESP_OK)
                        {
                            ESP_LOGI(TAG, "Attendance logged to LittleFS: ID=%d", tmp.id);

                            // Debug: Check total log count
                            uint32_t total_logs = 0;
                            if (littlefs_logger_get_count(&total_logs) == ESP_OK)
                            {
                                ESP_LOGI(TAG, "Total logs in LittleFS: %lu", total_logs);
                            }
                        }
                        else
                        {
                            ESP_LOGE(TAG, "Failed to log attendance to LittleFS");
                        }

                        // Search logs will be sent via bulk sync only
                        ESP_LOGI(TAG, "Attendance logged - will sync during bulk operation");
                    }
                    else
                    {
                        ESP_LOGE(TAG, "Failed to create attendance JSON");
                    }
                }
                else
                {
                    ESP_LOGW(TAG, "No fingerprint match found");
                }
                break;
            }

            case STATE_ENROLL:
            {
                // Get enrollment request from queue
                enroll_queue_item_t enroll_item;
                if (xQueueReceive(app_ctx.q_enroll_in, &enroll_item, 0) != pdTRUE)
                {
                    ESP_LOGW(TAG, "No enrollment request in queue");
                    state = STATE_SEARCH;
                    break;
                }

                ESP_LOGI(TAG, "Processing enrollment request - Place finger on sensor");

                ret = as608_do_enroll(&enroll_finger_id);
                if (ret == ESP_OK)
                {
                    ESP_LOGI(TAG, "Enrollment successful! Finger ID: %d", enroll_finger_id);

                    // Parse the original JSON and add finger_id
                    cJSON *json = cJSON_Parse(enroll_item.json_data);
                    if (json != NULL)
                    {
                        // Add enrollment specific fields
                        cJSON_AddStringToObject(json, "type", "enroll");
                        cJSON_AddNumberToObject(json, "finger_id", enroll_finger_id);

                        // Convert to string for HTTP posting
                        char *complete_json = cJSON_Print(json);
                        if (complete_json != NULL)
                        {
                            // Create HTTP POST queue item
                            http_post_queue_item_t post_item;
                            post_item.json_data = complete_json; // Will be freed by http_post_task
                            post_item.data_len = strlen(complete_json);

                            // Send to HTTP POST queue
                            if (xQueueSend(app_ctx.q_http_post, &post_item, pdMS_TO_TICKS(1000)) == pdTRUE)
                            {
                                ESP_LOGI(TAG, "Enrollment data queued for HTTP POST");
                            }
                            else
                            {
                                ESP_LOGE(TAG, "Failed to queue HTTP POST - freeing memory");
                                free(complete_json);
                            }
                        }

                        cJSON_Delete(json);
                    }
                    else
                    {
                        ESP_LOGE(TAG, "Failed to parse enrollment JSON");
                    }

                    // Reset to search mode
                    state = STATE_SEARCH;
                    enroll_step = 0;
                    enroll_retry_count = 0;
                    ESP_LOGI(TAG, "Enrollment completed, returning to search mode");
                }
                else
                {
                    enroll_retry_count++;
                    ESP_LOGW(TAG, "Enrollment failed, retry %d/%d", enroll_retry_count, MAX_ENROLL_RETRY);

                    if (enroll_retry_count >= MAX_ENROLL_RETRY)
                    {
                        ESP_LOGE(TAG, "Enrollment failed after %d retries, returning to search mode", MAX_ENROLL_RETRY);
                        state = STATE_SEARCH;
                        enroll_step = 0;
                        enroll_retry_count = 0;
                    }
                    else
                    {
                        ESP_LOGI(TAG, "Please remove finger and try again");

                        // Put the item back into queue for retry
                        if (xQueueSendToFront(app_ctx.q_enroll_in, &enroll_item, 0) != pdTRUE)
                        {
                            ESP_LOGE(TAG, "Failed to requeue enrollment item for retry");
                            state = STATE_SEARCH;
                            enroll_step = 0;
                            enroll_retry_count = 0;
                        }
                        vTaskDelay(pdMS_TO_TICKS(1000)); // Wait 1 second before next attempt
                    }
                }
                break;
            }

            case STATE_EMPTY:
                // Empty state - do nothing, already handled above
                ESP_LOGW(TAG, "Received IRQ in EMPTY state - ignoring");
                break;

            default:
                ESP_LOGW(TAG, "Unknown fingerprint state: %d", state);
                state = STATE_SEARCH; // Reset to safe state
                break;
            }
        }
    }
}

static void http_post_task(void *param)
{
    while (1)
    {
        // Wait for either queue data or event bits
        http_post_queue_item_t post_item;
        EventBits_t bits = 0;

        // Check for queue data first (enrollment data)
        if (xQueueReceive(app_ctx.q_http_post, &post_item, pdMS_TO_TICKS(100)) == pdTRUE)
        {
            ESP_LOGI(TAG, "HTTP POST task - processing enrollment data from queue");

            // Skip internet check - try POST directly
            esp_err_t init_result = http_client_init(HTTP_CLIENT_URL, HTTP_CLIENT_TIMEOUT);
            if (init_result == ESP_OK)
            {
                esp_err_t err = http_client_post(post_item.json_data);
                if (err == ESP_OK)
                {
                    ESP_LOGI(TAG, "Enrollment data posted successfully");
                }
                else
                {
                    ESP_LOGE(TAG, "Failed to post enrollment data");

                    // TODO: Optionally save to LittleFS for retry later
                    // littlefs_logger_add_raw_json(post_item.json_data);
                }
                http_client_cleanup();
            }
            else
            {
                ESP_LOGE(TAG, "Failed to initialize HTTP client for enrollment");
            }

            // Free the malloc'd JSON data
            free(post_item.json_data);
            continue;
        }

        // No immediate attendance log posting - all logs go through bulk sync only

        // Small delay to prevent busy waiting
        vTaskDelay(pdMS_TO_TICKS(50));
    }
}

static void gpio_task(void *param)
{
    gpio_event_t evt;
    while (1)
    {
        if (xQueueReceive(gpio_evt_queue, &evt, portMAX_DELAY))
        {
            ESP_LOGI(TAG, "GPIO event received: type=%d, pin=%lu", evt.type, evt.pin);

            switch (evt.type)
            {
            case EVT_AS608:
                ESP_LOGI(TAG, "AS608 interrupt triggered");
                xEventGroupSetBits(app_ctx.events, BIT_IRQ_AS608);
                break;

            case EVT_WIFI_WAKE_SYNC:
                ESP_LOGI(TAG, "Manual sync button pressed - triggering sync operation");

                // Just trigger event - non-blocking
                xEventGroupSetBits(app_ctx.events, BIT_WIFI_WAKE_SYNC);
                break;

            case EVT_EMPTY:
                ESP_LOGI(TAG, "Empty button pressed");
                xEventGroupSetBits(app_ctx.events, BIT_EMPTY);
                break;

            default:
                ESP_LOGW(TAG, "Unknown GPIO event type: %d", evt.type);
                break;
            }
        }
    }
}

void app_logic_init(void)
{
    ESP_LOGI(TAG, "Initializing app logic");

    app_ctx.events = xEventGroupCreate();
    if (app_ctx.events == NULL)
    {
        ESP_LOGE(TAG, "Failed to create event group");
        return;
    }

    // Create queues for new enrollment system
    app_ctx.q_enroll_in = xQueueCreate(5, sizeof(enroll_queue_item_t));
    app_ctx.q_http_post = xQueueCreate(10, sizeof(http_post_queue_item_t));

    if (app_ctx.q_enroll_in == NULL || app_ctx.q_http_post == NULL)
    {
        ESP_LOGE(TAG, "Failed to create queues");
        return;
    }

    ESP_LOGI(TAG, "Queues created successfully");

    // Create tasks
    xTaskCreate(finger_task, "finger_task", 4096, NULL, 5, NULL);
    xTaskCreate(http_post_task, "http_post_task", 10240, NULL, 4, NULL);
    xTaskCreate(gpio_task, "gpio_task", 2048, NULL, 3, NULL);
    xTaskCreate(wifi_management_task, "wifi_mgmt_task", 4096, NULL, 2, NULL);
    xTaskCreate(sync_operation_task, "sync_operation", 8192, NULL, 2, NULL);
    xTaskCreate(daily_sync_timer_task, "daily_sync_timer", 4096, NULL, 1, NULL);

    ESP_LOGI(TAG, "App logic initialized successfully");
}

void app_logic_system_init(void)
{
    ESP_LOGI(TAG, "==== SYSTEM INITIALIZATION START ====");

    // 1. Initialize NVS (required for WiFi)
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND)
    {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);
    ESP_LOGI(TAG, "NVS initialized");

    // 2. Initialize LittleFS Logger
    ret = littlefs_logger_init();
    if (ret == ESP_OK)
    {
        ESP_LOGI(TAG, "LittleFS Logger initialized successfully");
        uint32_t count;
        if (littlefs_logger_get_count(&count) == ESP_OK)
        {
            ESP_LOGI(TAG, "Total log entries: %lu", count);
        }
    }
    else
    {
        ESP_LOGE(TAG, "Failed to initialize LittleFS Logger");
    }

    // 3. Initialize GPIO
    gpio_init();
    ESP_LOGI(TAG, "GPIO initialized");

    // 4. Initialize UART for AS608 (AS608 tự init UART với queue)
    // uart_init_with_queue(AS608_UART_NUM, AS608_UART_TX_PIN, AS608_UART_RX_PIN, AS608_UART_BAUDRATE, &as608_get_queue());
    ESP_LOGI(TAG, "UART will be initialized by AS608 component");

    // 5. Initialize AS608 fingerprint sensor
    as608_init();
    ESP_LOGI(TAG, "AS608 fingerprint sensor initialized");

    // 6. Initialize WiFi
    wifi_init();
    ESP_LOGI(TAG, "WiFi initialized");

    // 7. Initialize time synchronization (after WiFi)
    time_sync_init();
    ESP_LOGI(TAG, "Time synchronization initialized");

    // 8. Initialize and start web server
    ret = start_webserver();
    if (ret == ESP_OK)
    {
        ESP_LOGI(TAG, "Web server started successfully");

        // Start mDNS service
        ret = mdns_start_once();
        if (ret == ESP_OK)
        {
            // Advertise HTTP service
            ret = mdns_advertise_service_http(80);
            if (ret == ESP_OK)
            {
                ESP_LOGI(TAG, "mDNS service ready");
            }
            else
            {
                ESP_LOGW(TAG, "Failed to advertise HTTP service");
            }
        }
        else
        {
            ESP_LOGW(TAG, "Failed to start mDNS service");
        }
    }
    else
    {
        ESP_LOGE(TAG, "Failed to start web server");
    }

    // 10. Initialize app logic (tasks, event groups, etc.)
    app_logic_init();
    ESP_LOGI(TAG, "App logic initialized");

    ESP_LOGI(TAG, "==== ALL COMPONENTS INITIALIZED ====");
    ESP_LOGI(TAG, "System ready");
}

void app_logic_trigger_manual_sync(void)
{
    ESP_LOGI(TAG, "Manual sync triggered from debug function");
    g_last_wifi_activity = xTaskGetTickCount(); // Mark WiFi activity
    xEventGroupSetBits(app_ctx.events, BIT_WIFI_WAKE_SYNC);
}

// New function that accepts raw JSON
esp_err_t app_logic_request_enroll(const char *json_data)
{
    if (json_data == NULL)
    {
        ESP_LOGE(TAG, "Invalid JSON data parameter");
        return ESP_ERR_INVALID_ARG;
    }

    ESP_LOGI(TAG, "Enroll request received - Raw JSON: %s", json_data);

    // Create enroll queue item with raw JSON
    enroll_queue_item_t item = {0};
    size_t json_len = strlen(json_data);
    if (json_len >= sizeof(item.json_data))
    {
        ESP_LOGE(TAG, "JSON data too large: %d bytes (max: %d)", json_len, sizeof(item.json_data) - 1);
        return ESP_ERR_INVALID_SIZE;
    }

    // Copy raw JSON data
    strcpy(item.json_data, json_data);
    item.finger_id = 0; // Will be filled later

    // Send to enrollment queue
    if (xQueueSend(app_ctx.q_enroll_in, &item, pdMS_TO_TICKS(1000)) != pdTRUE)
    {
        ESP_LOGE(TAG, "Failed to queue enrollment request - system busy");
        return ESP_ERR_TIMEOUT;
    }

    // Trigger enrollment process
    xEventGroupSetBits(app_ctx.events, BIT_ENROLL);
    ESP_LOGI(TAG, "Enrollment request queued successfully");

    return ESP_OK;
}

static esp_err_t create_attendance_json(uint16_t finger_id, const char *type, char *json_buffer, size_t buffer_size)
{
    if (json_buffer == NULL || type == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }

    cJSON *json = cJSON_CreateObject();
    if (json == NULL)
    {
        ESP_LOGE(TAG, "Failed to create JSON object");
        return ESP_ERR_NO_MEM;
    }

    // Add type field (search/enroll)
    cJSON_AddStringToObject(json, "type", type);

    // Add fingerprint data
    cJSON_AddNumberToObject(json, "finger_id", finger_id);

    // Add synchronized timestamp
    time_t synced_time = get_synchronized_time();
    cJSON_AddNumberToObject(json, "timestamp", (double)synced_time);

    // Convert to string
    char *json_string = cJSON_Print(json);
    if (json_string == NULL)
    {
        cJSON_Delete(json);
        ESP_LOGE(TAG, "Failed to print JSON");
        return ESP_ERR_NO_MEM;
    }

    // Copy to buffer
    if (strlen(json_string) >= buffer_size)
    {
        free(json_string);
        cJSON_Delete(json);
        ESP_LOGE(TAG, "JSON buffer too small");
        return ESP_ERR_INVALID_SIZE;
    }

    strcpy(json_buffer, json_string);

    // Cleanup
    free(json_string);
    cJSON_Delete(json);

    ESP_LOGI(TAG, "Created %s JSON: %s", type, json_buffer);
    return ESP_OK;
}

// Helper function to create enrollment JSON with student info
