#include "app_logic.h"
#include "mypn532.h"
#include "as608.h"
#include "littlefs_logger.h"
#include "nvs_flash.h"
#include "sync_service.h"
#include "http_client.h"
#include "esp_log.h"
#include "esp_task_wdt.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <time.h>
#include <string.h>
#include "cJSON.h"
#include "esp_mac.h"
#include "gpio.h"
#include "time_sync.h"
#include "web_portal.h"
#include "mywifi.h"

#define PN532_EVT_ENROLL_ACTIVE (1 << 0)

static const char *TAG = "APP_LOGIC";

static void on_button_short_press(void);
static void on_button_long_press(void);

EventGroupHandle_t g_pn532_evt = NULL;

static time_t get_current_time(void)
{
    time_t now;
    time(&now);

    if (now < 1000000000)
    {
        ESP_LOGW(TAG, "RTC not synchronized yet - using fallback time");
        return 0;
    }

    return now;
}

esp_err_t app_enroll_member(const enroll_request_t *request, enroll_result_t *result)
{
    memset(result, 0, sizeof(*result));

    ESP_LOGI(TAG, "========================================");
    ESP_LOGI(TAG, "🚀 STARTING ENROLLMENT");
    ESP_LOGI(TAG, "========================================");

    if (!request || request->name[0] == '\0' || request->student_id[0] == '\0')
    {
        ESP_LOGE(TAG, "Invalid input parameters");
        result->status = ENROLL_STATUS_INVALID_INPUT;
        return ESP_FAIL;
    }

    ESP_LOGI(TAG, "Name: %s", request->name);
    ESP_LOGI(TAG, "Student ID: %s", request->student_id);
    ESP_LOGI(TAG, "Class: %s", request->class_name);

    esp_err_t ret = ESP_FAIL;
    uint16_t finger_id = 0;

    ESP_LOGI(TAG, "");
    ESP_LOGI(TAG, "STEP 1: FINGERPRINT ENROLLMENT");
    ESP_LOGI(TAG, "----------------------------------------");

    ESP_LOGI(TAG, "Calling as608_do_enroll()...");
    ret = as608_do_enroll(&finger_id);

    ESP_LOGI(TAG, "as608_do_enroll() returned: 0x%X (%s)", ret, esp_err_to_name(ret));

    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "STEP 1 FAILED: Fingerprint enrollment failed!");
        ESP_LOGE(TAG, "Error: %s", esp_err_to_name(ret));
        result->status = ENROLL_STATUS_FINGER_FAILED;
        return ret;
    }

    result->finger_id = finger_id;
    ESP_LOGI(TAG, "STEP 1 SUCCESS: Fingerprint ID = %d", finger_id);

    ESP_LOGI(TAG, "");
    ESP_LOGI(TAG, "STEP 2: RFID CARD SCANNING");
    ESP_LOGI(TAG, "----------------------------------------");

    if (g_pn532_evt)
    {
        xEventGroupSetBits(g_pn532_evt, PN532_EVT_ENROLL_ACTIVE);
    }

    uint8_t uid[10] = {0};
    uint8_t uid_len = 0;
    ret = mypn532_read_mifare_card_for_enroll(
        uid,
        &uid_len,
        PN532_ENROLL_MAX_RETRIES,
        PN532_ENROLL_TIMEOUT_MS);
    vTaskDelay(pdMS_TO_TICKS(3000));
    if (g_pn532_evt)
    {
        xEventGroupClearBits(g_pn532_evt, PN532_EVT_ENROLL_ACTIVE);
    }

    if (ret != ESP_OK || uid_len == 0)
    {
        ESP_LOGE(TAG, "STEP 2 FAILED: Card scan timeout (15s)");
        ESP_LOGW(TAG, "Rolling back fingerprint ID %d...", finger_id);

        esp_err_t del_ret = as608_delete_fingerprint(finger_id);
        if (del_ret == ESP_OK)
        {
            ESP_LOGI(TAG, "Fingerprint rolled back successfully");
        }
        else
        {
            ESP_LOGE(TAG, "Failed to rollback fingerprint: %s", esp_err_to_name(del_ret));
        }

        result->status = ENROLL_STATUS_CARD_TIMEOUT;
        return ESP_ERR_TIMEOUT;
    }

    size_t need = (size_t)uid_len * 2;
    if (need >= sizeof(result->card_uid))
        need = sizeof(result->card_uid) - 1;

    for (size_t i = 0; i < need / 2; i++)
    {
        snprintf(result->card_uid + (i * 2), 3, "%02X", uid[i]);
    }

    ESP_LOGI(TAG, "STEP 2 SUCCESS: Card UID = %s", result->card_uid);
    ESP_LOGI(TAG, "PLEASE REMOVE YOUR CARD NOW!");

    ESP_LOGI(TAG, "");
    ESP_LOGI(TAG, "STEP 3: SENDING TO SERVER");
    ESP_LOGI(TAG, "----------------------------------------");

    cJSON *root = cJSON_CreateObject();
    if (!root)
    {
        ESP_LOGE(TAG, "Failed to create JSON object");
        as608_delete_fingerprint(finger_id);
        result->status = ENROLL_STATUS_SEND_FAILED;
        return ESP_FAIL;
    }

    cJSON_AddStringToObject(root, "type", "enroll");
    cJSON_AddStringToObject(root, "fullname", request->name);
    cJSON_AddStringToObject(root, "mssv", request->student_id);
    cJSON_AddStringToObject(root, "clazz", request->class_name);
    cJSON_AddNumberToObject(root, "finger_id", finger_id);
    cJSON_AddStringToObject(root, "rfid_uid", result->card_uid);

    char *json_str = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);

    if (!json_str)
    {
        ESP_LOGE(TAG, "Failed to serialize JSON");
        as608_delete_fingerprint(finger_id);
        result->status = ENROLL_STATUS_SEND_FAILED;
        return ESP_FAIL;
    }

    ESP_LOGI(TAG, "JSON payload: %s", json_str);

    ESP_LOGI(TAG, "Initializing HTTP client...");

    ESP_LOGI(TAG, "Posting to GAS...");

    if (is_internet_connected())
    {
        ESP_LOGI(TAG, "Internet is connected.");
    }
    else
    {
        ESP_LOGI(TAG, "Internet is NOT connected.");
    }

    ret = http_client_post(json_str);

    ESP_LOGI(TAG, "HTTP POST result: 0x%X (%s)", ret, esp_err_to_name(ret));

    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "STEP 3 FAILED: HTTP POST failed");
        ESP_LOGW(TAG, "Rolling back fingerprint ID %d...", finger_id);

        as608_delete_fingerprint(finger_id);
        result->status = ENROLL_STATUS_SEND_FAILED;
        return ret;
    }

    ESP_LOGI(TAG, "STEP 3 SUCCESS: Data sent to server");

    ESP_LOGI(TAG, "");
    ESP_LOGI(TAG, "========================================");
    ESP_LOGI(TAG, "ENROLLMENT COMPLETED!");
    ESP_LOGI(TAG, "========================================");
    ESP_LOGI(TAG, "Name: %s", request->name);
    ESP_LOGI(TAG, "Student ID: %s", request->student_id);
    ESP_LOGI(TAG, "Finger ID: %d", finger_id);
    ESP_LOGI(TAG, "Card UID: %s", result->card_uid);
    ESP_LOGI(TAG, "========================================");

    ESP_LOGI(TAG, "System ready for attendance scanning");

    result->status = ENROLL_STATUS_SUCCESS;
    return ESP_OK;
}

void pn532_task(void *pvParameters)
{
    ESP_LOGI(TAG, "Card Scanner Ready - Waiting for Mifare 1K...");

    while (1)
    {
        if (g_pn532_evt)
        {
            EventBits_t bits = xEventGroupGetBits(g_pn532_evt);
            if (bits & PN532_EVT_ENROLL_ACTIVE)
            {
                vTaskDelay(pdMS_TO_TICKS(50));
                continue;
            }
        }

        uint8_t uid[10] = {0};
        uint8_t uid_len = 0;
        esp_err_t ret = mypn532_autopoll_read_mifare1k_uid(
            uid, &uid_len,
            0xFF,
            2,
            -1);

        if (ret == ESP_OK && uid_len > 0)
        {
            char uid_colon[3 * 10 + 1] = {0};
            int pos = 0;
            for (uint8_t i = 0; i < uid_len; ++i)
                pos += snprintf(&uid_colon[pos], sizeof(uid_colon) - pos,
                                "%02X%s", uid[i], (i + 1 < uid_len) ? ":" : "");

            char uid_hex[2 * sizeof(uid) + 1] = {0};
            for (int i = 0; i < uid_len; i++)
                snprintf(uid_hex + (i * 2), 3, "%02X", uid[i]);

            time_t current_time = get_current_time();
            ESP_LOGI(TAG, "Card Detected - UID: %s (%d bytes)", uid_colon, uid_len);

            attendance_record_t record = {
                .type = ATTENDANCE_TYPE_CARD,
                .timestamp = current_time,
            };
            strncpy(record.data.card.uid, uid_hex, sizeof(record.data.card.uid) - 1);
            record.data.card.uid_len = uid_len;

            esp_err_t log_ret = littlefs_logger_log_attendance(&record);
            if (log_ret == ESP_OK)
            {
                ESP_LOGI(TAG, "Card attendance logged successfully");
            }
            else
            {
                ESP_LOGE(TAG, "Failed to log card attendance: %s", esp_err_to_name(log_ret));
            }

            vTaskDelay(pdMS_TO_TICKS(2000));
        }
        else if (ret == ESP_ERR_NOT_FOUND || ret == ESP_ERR_TIMEOUT)
        {
            vTaskDelay(pdMS_TO_TICKS(50));
        }
        else
        {
            ESP_LOGW(TAG, "AutoPoll error: %s", esp_err_to_name(ret));
            vTaskDelay(pdMS_TO_TICKS(100));
        }
    }
}

static void as608_task(void *pvParameters)
{
    ESP_LOGI(TAG, "Fingerprint Scanner Ready");
    finger_data_t finger_data;
    esp_err_t ret;
    while (1)
    {
        ret = as608_do_search(&finger_data);
        if (ret == ESP_OK)
        {
            time_t current_time = get_current_time();
            attendance_record_t record = {
                .type = ATTENDANCE_TYPE_FINGERPRINT,
                .timestamp = current_time,
                .data.fingerprint = {
                    .finger_id = finger_data.id,
                    .match_score = finger_data.score}};
            esp_err_t log_ret = littlefs_logger_log_attendance(&record);
            if (log_ret == ESP_OK)
            {
                ESP_LOGI(TAG, "Fingerprint attendance logged successfully");
            }
            else
            {
                ESP_LOGE(TAG, "Failed to log fingerprint attendance");
            }
        }
        else
        {
            ESP_LOGW(TAG, "Fingerprint not found");
        }
        vTaskDelay(pdMS_TO_TICKS(2000));
    }
}

static void create_tasks(void)
{
    ESP_LOGI(TAG, "========================================");
    ESP_LOGI(TAG, "Creating Tasks");
    ESP_LOGI(TAG, "========================================");

    // ===== PN532 TASK - CPU 0 =====
    BaseType_t ret1 = xTaskCreatePinnedToCore(
        pn532_task,
        "pn532_task",
        8192,
        NULL,
        5,
        NULL,
        0 // ← CPU 0
    );

    if (g_pn532_evt == NULL)
    {
        g_pn532_evt = xEventGroupCreate();
        if (g_pn532_evt == NULL)
        {
            ESP_LOGE("RFID", "Failed to create PN532 event group");
            return;
        }
    }

    if (ret1 == pdPASS)
    {
        ESP_LOGI(TAG, "✅ PN532 task created on CPU 0");
    }
    else
    {
        ESP_LOGE(TAG, "❌ Failed to create PN532 task!");
        return;
    }

    // ===== AS608 TASK - CPU 1 =====
    BaseType_t ret2 = xTaskCreatePinnedToCore(
        as608_task,
        "as608_task",
        8196,
        NULL,
        3,
        NULL,
        1 // ← CPU 1 (KHÁC với PN532)
    );

    if (ret2 == pdPASS)
    {
        ESP_LOGI(TAG, "✅ AS608 task created on CPU 1");
    }
    else
    {
        ESP_LOGE(TAG, "❌ Failed to create AS608 task!");
        return;
    }

    ESP_LOGI(TAG, "========================================");
    ESP_LOGI(TAG, "✅ All tasks created successfully");
    ESP_LOGI(TAG, "CPU 0: pn532_task");
    ESP_LOGI(TAG, "CPU 1: as608_task");
    ESP_LOGI(TAG, "========================================");
}

void time_sync_on_boot(void)
{
    if (!time_sync_need_boot_sync())
    {
        ESP_LOGI("TIME_SYNC", "Boot time seems OK, skip forced NTP");
        return;
    }

    ESP_LOGW("TIME_SYNC", "Boot needs NTP sync, trying WiFi + SNTP...");

    esp_err_t wret = wifi_wait_connected(12000);
    if (wret != ESP_OK)
    {
        wifi_stop();
        ESP_LOGE("TIME_SYNC", "wifi_connect_blocking failed: %s", esp_err_to_name(wret));
        return;
    }

    esp_err_t tret = time_sync_blocking(20000);
    if (tret == ESP_OK)
    {
        ESP_LOGI("TIME_SYNC", "Boot NTP sync OK");
    }
    else
    {
        wifi_stop();
        ESP_LOGW("TIME_SYNC", "Boot NTP sync FAILED: %s", esp_err_to_name(tret));
    }
}

esp_err_t app_logic_init(void)
{
    nvs_flash_init();

    gpio_button_init();
    gpio_button_set_short_press_callback(on_button_short_press);
    gpio_button_set_long_press_callback(on_button_long_press);

    as608_init();

    mypn532_init();

    littlefs_logger_init();

    wifi_init();

    time_sync_init();
    time_sync_on_boot();

    http_client_init();

    sync_service_init();
    sync_service_set_daily_time(23, 0);
    sync_service_start();

    web_portal_init();

    create_tasks();
    return ESP_OK;
}

esp_err_t app_members_list_json(char *out_json, size_t max_len)
{
    if (!out_json || max_len == 0)
        return ESP_ERR_INVALID_ARG;

    char body[4096];
    esp_err_t err = http_client_get(body, sizeof(body));
    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "app_members_list_json: http_client_get failed: %s", esp_err_to_name(err));
        strncpy(out_json, "[]", max_len);
        out_json[max_len - 1] = '\0';
        return err;
    }

    size_t body_len = strlen(body);
    ESP_LOGI(TAG, "app_members_list_json: body len=%d", (int)body_len);

    char *start = strchr(body, '[');
    char *end = NULL;
    if (start)
    {
        end = strrchr(start, ']');
    }

    if (!start || !end || end <= start)
    {
        ESP_LOGW(TAG, "app_members_list_json: JSON array not found in body");
        strncpy(out_json, "[]", max_len);
        out_json[max_len - 1] = '\0';
        return ESP_OK;
    }

    size_t json_len = (size_t)(end - start + 1);
    if (json_len >= max_len)
        json_len = max_len - 1;

    memcpy(out_json, start, json_len);
    out_json[json_len] = '\0';

    ESP_LOGI(TAG, "app_members_list_json: extracted JSON: %s", out_json);
    return ESP_OK;
}

esp_err_t app_delete_member(const char *mssv, int finger_id)
{
    esp_err_t err;

    if (finger_id >= 0)
    {
        ESP_LOGI(TAG, "Deleting fingerprint id=%d on AS608", finger_id);
        err = as608_delete_fingerprint((uint16_t)finger_id);
        if (err != ESP_OK)
        {
            ESP_LOGE(TAG, "as608_delete_fingerprint failed: %s", esp_err_to_name(err));
            return err;
        }

        ESP_LOGI(TAG, "AS608: delete fingerprint %d OK", finger_id);
    }
    else
    {
        ESP_LOGW(TAG, "finger_id < 0, skip AS608 delete");
    }

    char payload[256];
    int n = snprintf(payload, sizeof(payload),
                     "{\"type\":\"delete\",\"mssv\":\"%s\",\"finger_id\":%d}",
                     mssv ? mssv : "", finger_id);

    if (n <= 0 || n >= (int)sizeof(payload))
    {
        ESP_LOGE(TAG, "payload too long");
        return ESP_ERR_NO_MEM;
    }

    ESP_LOGI(TAG, "Posting DELETE to GAS: %s", payload);

    err = http_client_post(payload);

    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "http_client_post(delete) failed: %s", esp_err_to_name(err));
        return err;
    }

    ESP_LOGI(TAG, "GAS delete OK (mssv=%s, finger_id=%d)", mssv ? mssv : "", finger_id);
    ESP_LOGI(TAG, "Delete member OK (mssv=%s, finger_id=%d)", mssv ? mssv : "", finger_id);

    return ESP_OK;
}

esp_err_t app_update_member(const member_update_request_t *req)
{
    if (!req)
    {
        ESP_LOGE(TAG, "app_update_member: req is NULL");
        return ESP_ERR_INVALID_ARG;
    }

    if (req->mssv[0] == '\0' || req->name[0] == '\0' || req->class_name[0] == '\0')
    {
        ESP_LOGE(TAG, "app_update_member: missing fields (mssv/name/class)");
        return ESP_ERR_INVALID_ARG;
    }

    char payload[256];
    int n = snprintf(payload, sizeof(payload),
                     "{\"type\":\"update\",\"mssv\":\"%s\",\"fullname\":\"%s\",\"clazz\":\"%s\"}",
                     req->mssv, req->name, req->class_name);

    if (n <= 0 || n >= (int)sizeof(payload))
    {
        ESP_LOGE(TAG, "app_update_member: payload too long");
        return ESP_ERR_NO_MEM;
    }

    ESP_LOGI(TAG, "Posting UPDATE to GAS: %s", payload);

    esp_err_t err = http_client_post(payload);

    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "http_client_post(update) failed: %s", esp_err_to_name(err));
        return err;
    }

    ESP_LOGI(TAG, "Update member OK (mssv=%s, name=%s, class=%s)",
             req->mssv, req->name, req->class_name);

    return ESP_OK;
}

static void on_button_short_press(void)
{
    ESP_LOGI(TAG, "BUTTON SHORT PRESS (hiện chưa làm gì)");
}

static void on_button_long_press(void)
{
    ESP_LOGI(TAG, "BUTTON LONG PRESS -> toggle web portal");

    if (web_portal_is_open())
    {
        web_portal_close();
    }
    else
    {
        esp_err_t err = web_portal_open();
        if (err != ESP_OK)
        {
            ESP_LOGW(TAG, "web_portal_open failed: %s", esp_err_to_name(err));
        }
    }
}
