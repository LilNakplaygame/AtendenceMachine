#include "app_logic.h"
#include "as608.h"
#include "http_client.h"
#include "cJSON.h"
#include "esp_log.h"
#include "time_sync.h"
#include "gpio.h"
#include "littlefs_logger.h"
#include "mywifi.h"
#include "uart.h"
#include "http_server.h"
#include "mdns_helper.h"
#include "nvs_flash.h"

#define MAX_ENROLL_RETRY 3
#define ENROLL_WAIT_IRQ_MS 5000
#define HTTP_POST_INTERVAL 5000
#define HTTP_BUFFER_MAX 20
#define WIFI_SLEEP_TIMEOUT_MS 900000 // 15 minutes (900 seconds) timeout to sleep WiFi
#define DAILY_SYNC_HOUR 23           // Daily sync at 23:30 (11:30 PM)
#define DAILY_SYNC_MINUTE 30

static const char *TAG = "APP_LOGIC";

static app_context_t app_ctx;
static TickType_t g_last_wifi_activity = 0;

// Function declarations
static void daily_sync_timer_task(void *param);
static void bulk_sync_task(void *param);
static void finger_task(void *param);
static void http_post_task(void *param);
static void gpio_task(void *param);
static void wifi_management_task(void *param);

// Helper functions for JSON creation
static esp_err_t create_attendance_json(uint16_t finger_id, uint16_t confidence, const char *type, char *json_buffer, size_t buffer_size);
static esp_err_t create_enroll_json(const enroll_infor *info, uint16_t finger_id, char *json_buffer, size_t buffer_size);

static void daily_sync_timer_task(void *param)
{
    while (1)
    {
        time_t now;
        struct tm timeinfo;
        time(&now);
        localtime_r(&now, &timeinfo);

        if (timeinfo.tm_hour == DAILY_SYNC_HOUR && timeinfo.tm_min == DAILY_SYNC_MINUTE)
        {
            ESP_LOGI(TAG, "Daily sync time reached, triggering bulk sync");
            g_last_wifi_activity = xTaskGetTickCount();
            xEventGroupSetBits(app_ctx.events, BIT_WIFI_WAKE_SYNC);
            vTaskDelay(pdMS_TO_TICKS(70000)); // Wait 70 seconds to avoid multiple triggers
        }
        vTaskDelay(pdMS_TO_TICKS(60000)); // Check every minute
    }
}

static void bulk_sync_task(void *param)
{
    while (1)
    {
        EventBits_t bits = xEventGroupWaitBits(app_ctx.events, BIT_WIFI_WAKE_SYNC, pdTRUE, pdFALSE, portMAX_DELAY);

        if (bits & BIT_WIFI_WAKE_SYNC)
        {
            ESP_LOGI(TAG, "Bulk sync started");

            // Check if connected to internet
            if (is_internet_connected())
            {
                uint32_t log_count = 0;
                littlefs_logger_get_count(&log_count);
                ESP_LOGI(TAG, "Starting sync with %lu logs in LittleFS", log_count);

                char logs_json[4096] = {0};
                esp_err_t read_result = littlefs_read_all_logs(logs_json, sizeof(logs_json));
                if (read_result == ESP_OK && strlen(logs_json) > 0)
                {
                    http_client_init(HTTP_CLIENT_URL, HTTP_CLIENT_TIMEOUT);
                    esp_err_t err = http_client_post(logs_json);
                    if (err == ESP_OK)
                    {
                        littlefs_logger_clear_all();
                    }
                    http_client_cleanup();
                }
                else
                {
                    ESP_LOGW(TAG, "No logs to sync or read failed");
                }
            }
            else
            {
                ESP_LOGW(TAG, "No internet connection for bulk sync");
            }

            ESP_LOGI(TAG, "Bulk sync task completed");
        }
    }
}

static void wifi_management_task(void *param)
{
    bool wifi_sleeping = false;
    g_last_wifi_activity = xTaskGetTickCount(); // Initialize

    while (1)
    {
        // Check every 30 seconds
        vTaskDelay(pdMS_TO_TICKS(30000));

        TickType_t current_time = xTaskGetTickCount();
        EventBits_t current_bits = xEventGroupGetBits(app_ctx.events);

        if (wifi_sleeping && (current_bits & BIT_WIFI_WAKE_SYNC))
        {
            ESP_LOGI(TAG, "Waking WiFi for sync");
            wifi_wake_up();
            wifi_sleeping = false;
            g_last_wifi_activity = current_time;
        }
    }
}

static void finger_task(void *param)
{
    finger_state_t state = STATE_SEARCH;
    esp_err_t ret;

    while (1)
    {
        EventBits_t bits = xEventGroupWaitBits(app_ctx.events,
                                               BIT_ENROLL | BIT_EMPTY | BIT_IRQ,
                                               pdTRUE, pdFALSE, portMAX_DELAY);

        if (bits & BIT_ENROLL)
        {
            state = STATE_ENROLL;
            ESP_LOGI(TAG, "Starting enrollment");
        }

        if (bits & BIT_EMPTY)
        {
            ESP_LOGI(TAG, "Emptying fingerprint database");
            as608_do_empty();
            continue;
        }

        if (bits & BIT_IRQ)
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
                    esp_err_t json_result = create_attendance_json(tmp.id, tmp.score, "search", attendance_json, sizeof(attendance_json));

                    if (json_result == ESP_OK)
                    {
                        // Log to LittleFS with the JSON data
                        esp_err_t log_result = littlefs_logger_add_entry(tmp.id, 0);
                        if (log_result == ESP_OK)
                        {
                            ESP_LOGI(TAG, "Log saved to LittleFS: ID=%d", tmp.id);

                            // Debug: Check total log count
                            uint32_t total_logs = 0;
                            if (littlefs_logger_get_count(&total_logs) == ESP_OK)
                            {
                                ESP_LOGI(TAG, "Total logs in LittleFS: %lu", total_logs);
                            }
                        }

                        // Trigger immediate HTTP POST with search JSON
                        xEventGroupSetBits(app_ctx.events, BIT_POST);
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
                // Enrollment logic would go here
                ESP_LOGI(TAG, "Enrollment not implemented yet");
                state = STATE_SEARCH;
                break;
            case STATE_EMPTY:
                // Empty state - do nothing
                break;
            }
        }
    }
}

static void http_post_task(void *param)
{
    while (1)
    {
        EventBits_t bits = xEventGroupWaitBits(app_ctx.events, BIT_POST, pdTRUE, pdFALSE, portMAX_DELAY);

        if (bits & BIT_POST)
        {
            ESP_LOGI(TAG, "HTTP POST task triggered - sending immediate attendance log");

            // Check if connected to internet
            if (is_internet_connected())
            {
                // Get the latest log entries for immediate sending
                uint32_t log_count = 0;
                if (littlefs_logger_get_count(&log_count) == ESP_OK && log_count > 0)
                {
                    char logs_json[1024] = {0};
                    esp_err_t read_result = littlefs_read_all_logs(logs_json, sizeof(logs_json));
                    if (read_result == ESP_OK && strlen(logs_json) > 0)
                    {
                        // Initialize HTTP client and post
                        esp_err_t init_result = http_client_init(HTTP_CLIENT_URL, HTTP_CLIENT_TIMEOUT);
                        if (init_result == ESP_OK)
                        {
                            esp_err_t err = http_client_post(logs_json);
                            if (err == ESP_OK)
                            {
                                ESP_LOGI(TAG, "✓ Immediate attendance log posted successfully");
                            }
                            else
                            {
                                ESP_LOGE(TAG, "✗ Failed to post immediate attendance log");
                            }
                            http_client_cleanup();
                        }
                    }
                }
            }
            else
            {
                ESP_LOGW(TAG, "No internet connection for immediate post - log saved locally");
            }

            vTaskDelay(pdMS_TO_TICKS(100));
        }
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
                xEventGroupSetBits(app_ctx.events, BIT_IRQ);
                break;

            case EVT_ENROLL:
                ESP_LOGI(TAG, "Enroll button pressed - waking WiFi");
                g_last_wifi_activity = xTaskGetTickCount();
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

    // Create tasks
    xTaskCreate(finger_task, "finger_task", 4096, NULL, 5, NULL);
    xTaskCreate(http_post_task, "http_post_task", 4096, NULL, 4, NULL);
    xTaskCreate(gpio_task, "gpio_task", 2048, NULL, 3, NULL);
    xTaskCreate(wifi_management_task, "wifi_mgmt_task", 4096, NULL, 2, NULL);
    xTaskCreate(bulk_sync_task, "bulk_sync_task", 8192, NULL, 1, NULL);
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
    ESP_LOGI(TAG, "✓ NVS initialized");

    // 2. Initialize LittleFS Logger
    esp_err_t logger_ret = littlefs_logger_init();
    if (logger_ret == ESP_OK)
    {
        ESP_LOGI(TAG, "✓ LittleFS Logger initialized successfully");
        uint32_t count;
        if (littlefs_logger_get_count(&count) == ESP_OK)
        {
            ESP_LOGI(TAG, "  Total log entries: %lu", count);
        }
    }
    else
    {
        ESP_LOGE(TAG, "✗ Failed to initialize LittleFS Logger");
    }

    // 3. Initialize GPIO
    gpio_init();
    ESP_LOGI(TAG, "✓ GPIO initialized");

    // 4. Initialize UART for AS608
    uart_init(AS608_UART_NUM, AS608_UART_TX_PIN, AS608_UART_RX_PIN, AS608_UART_BAUDRATE);
    ESP_LOGI(TAG, "✓ UART initialized");

    // 5. Initialize AS608 fingerprint sensor
    as608_init(AS608_SEC_LEVEL, AS608_ADDR, AS608_DATA_PACKET_SIZE, AS608_BAUD_SETTTING);
    ESP_LOGI(TAG, "✓ AS608 fingerprint sensor initialized");

    // 6. Initialize WiFi
    wifi_init();
    ESP_LOGI(TAG, "✓ WiFi initialized");

    // 7. Initialize and start web server
    ret = start_webserver();
    if (ret == ESP_OK)
    {
        ESP_LOGI(TAG, "✓ Web server started");
        // 8. Start mDNS service
        mdns_advertise_service_http(80);
        ESP_LOGI(TAG, "✓ mDNS service advertised");
    }
    else
    {
        ESP_LOGE(TAG, "✗ Failed to start web server");
    }

    // 9. Initialize app logic (tasks, event groups, etc.)
    app_logic_init();
    ESP_LOGI(TAG, "✓ App logic initialized");

    ESP_LOGI(TAG, "==== ALL COMPONENTS INITIALIZED ====");
    ESP_LOGI(TAG, "System ready. Web interface: http://esp32.local or http://<IP>");
}

void app_logic_trigger_manual_sync(void)
{
    ESP_LOGI(TAG, "Manual sync triggered from debug function");
    g_last_wifi_activity = xTaskGetTickCount(); // Mark WiFi activity
    xEventGroupSetBits(app_ctx.events, BIT_WIFI_WAKE_SYNC);
}

esp_err_t app_logic_request_enroll(const enroll_infor *in)
{
    if (in == NULL)
    {
        ESP_LOGE(TAG, "Invalid enroll info parameter");
        return ESP_ERR_INVALID_ARG;
    }

    ESP_LOGI(TAG, "Enroll request received: MSSV=%s, Name=%s, Class=%s",
             in->mssv, in->fullname, in->class);

    // Create enrollment JSON
    char enroll_json[1024] = {0};
    uint16_t next_finger_id = 1; // TODO: Get next available finger ID from AS608

    esp_err_t json_result = create_enroll_json(in, next_finger_id, enroll_json, sizeof(enroll_json));
    if (json_result == ESP_OK)
    {
        // Send enrollment data to server immediately if connected
        if (is_internet_connected())
        {
            esp_err_t init_result = http_client_init(HTTP_CLIENT_URL, HTTP_CLIENT_TIMEOUT);
            if (init_result == ESP_OK)
            {
                esp_err_t post_result = http_client_post(enroll_json);
                if (post_result == ESP_OK)
                {
                    ESP_LOGI(TAG, "✓ Enrollment data sent to server successfully");
                }
                else
                {
                    ESP_LOGE(TAG, "✗ Failed to send enrollment data to server");
                }
                http_client_cleanup();
            }
        }
        else
        {
            ESP_LOGW(TAG, "No internet connection - enrollment data will be stored locally");
        }
    }
    else
    {
        ESP_LOGE(TAG, "Failed to create enrollment JSON");
        return json_result;
    }

    // Trigger enrollment process with fingerprint sensor
    xEventGroupSetBits(app_ctx.events, BIT_ENROLL);

    return ESP_OK;
}

// Helper function to create attendance JSON with type field
static esp_err_t create_attendance_json(uint16_t finger_id, uint16_t confidence, const char *type, char *json_buffer, size_t buffer_size)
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
    cJSON_AddNumberToObject(json, "confidence", confidence);

    // Add timestamp
    time_t now;
    time(&now);
    cJSON_AddNumberToObject(json, "timestamp", (double)now);

    // Add device info
    cJSON_AddStringToObject(json, "device", "ESP32-AttendanceDevice");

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
static esp_err_t create_enroll_json(const enroll_infor *info, uint16_t finger_id, char *json_buffer, size_t buffer_size)
{
    if (json_buffer == NULL || info == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }

    cJSON *json = cJSON_CreateObject();
    if (json == NULL)
    {
        ESP_LOGE(TAG, "Failed to create enrollment JSON object");
        return ESP_ERR_NO_MEM;
    }

    // Add type field
    cJSON_AddStringToObject(json, "type", "enroll");

    // Add student information
    cJSON_AddStringToObject(json, "mssv", info->mssv);
    cJSON_AddStringToObject(json, "fullname", info->fullname);
    cJSON_AddStringToObject(json, "class", info->class);
    cJSON_AddNumberToObject(json, "finger_id", finger_id);

    // Add timestamp
    time_t now;
    time(&now);
    cJSON_AddNumberToObject(json, "timestamp", (double)now);

    // Add device info
    cJSON_AddStringToObject(json, "device", "ESP32-AttendanceDevice");

    // Convert to string
    char *json_string = cJSON_Print(json);
    if (json_string == NULL)
    {
        cJSON_Delete(json);
        ESP_LOGE(TAG, "Failed to print enrollment JSON");
        return ESP_ERR_NO_MEM;
    }

    // Copy to buffer
    if (strlen(json_string) >= buffer_size)
    {
        free(json_string);
        cJSON_Delete(json);
        ESP_LOGE(TAG, "Enrollment JSON buffer too small");
        return ESP_ERR_INVALID_SIZE;
    }

    strcpy(json_buffer, json_string);

    // Cleanup
    free(json_string);
    cJSON_Delete(json);

    ESP_LOGI(TAG, "Created enrollment JSON: %s", json_buffer);
    return ESP_OK;
}