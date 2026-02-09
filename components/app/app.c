#include "app.h"
#include <string.h>
#include <strings.h>
#include <time.h>
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/event_groups.h"
#include "cJSON.h"
#include "esp_pm.h"

#include "nfc_service.h"
#include "as608_service.h"
#include "app_button.h"
#include "wifi_manager.h"
#include "app_mdns.h"
#include "http_client_.h"
#include "sync_service.h"
#include "web_portal.h"
#include "time_sync.h"
#include "nvs_flash.h"
#include "Sheet.h"

// TFT Display - Set to 1 to enable, 0 to disable
#define ENABLE_TFT 0

#if ENABLE_TFT
#include "bsp_data_spi_bus.h"
#include "audio.h"
#include "TFT.h"
#endif

#include <stdio.h>

static const char *TAG = "APP";
#define TASK_STACK_SIZE 4096
#define FP_ENROLL_TIMEOUT_MS 10000
#define CARD_ENROLL_TIMEOUT_MS 10000
#define BIT_ENROLL_FINGER (1 << 0)
#define BIT_ENROLL_RFID (1 << 1)

bool interrupt = false;

static EventGroupHandle_t s_evt_group;
static QueueHandle_t s_rfid_enroll_queue = NULL;
static QueueHandle_t s_fp_enroll_queue = NULL;

static esp_err_t _step_scan_finger(uint16_t *out_id);
static esp_err_t _step_scan_card(char *out_uid, size_t max_len);
static esp_err_t _step_sync_server(const app_user_t *info, uint16_t fid, const char *uid);
static void _rollback(uint16_t fid);

static void task_rfid(void *arg);
static void task_finger(void *arg);
static void cb_btn_long(void);

#if ENABLE_TFT
TaskHandle_t TFT_task_handle = NULL;
TaskHandle_t audio_task_handle = NULL;
QueueHandle_t QueuetoTFT;
QueueHandle_t QueuetoSpeaker;

bool has_new_request()
{
    return (uxQueueMessagesWaiting(QueuetoTFT) > 0);
}
#endif

void init()
{
    data_spi_bus_init();
    SDcard_Init();
    Sheet_Init_Mutex();
#if ENABLE_TFT
    TFT_Init();
    W25Q_init();
    Speaker_Init();
#endif
    Sheet_FactoryReset();
}

#if ENABLE_TFT
void TFT_task(void *pvParameters)
{
    display_t msg;
    while (1)
    {
        xQueueReceive(QueuetoTFT, &msg, portMAX_DELAY);
        interrupt = false;
        TFT_Unsleep();
        TFT_ShowImageFromSD(msg.image_name);
        vTaskDelay(pdMS_TO_TICKS(50)); // Yield CPU cho RFID task
        TickType_t start_tick = xTaskGetTickCount();
        while (xTaskGetTickCount() - start_tick < pdMS_TO_TICKS(2000))
        {
            if (has_new_request())
            {
                interrupt = true;
                break;
            }
        }
        if (interrupt)
            continue;
        if (msg.gif_name != -1)
        {
            xQueueSend(QueuetoSpeaker, &msg, portMAX_DELAY);
            for (int i = 0; i < 4; i++)
            {
                if (interrupt)
                    break;
                TFT_ShowGIFfromEEPROM(msg.gif_name);
                vTaskDelay(pdMS_TO_TICKS(20)); // Yield CPU giữa các frame GIF
            }
        }
        TFT_FillScreen(TFT_WHITE);
        vTaskDelay(pdMS_TO_TICKS(100));
        TFT_Sleep();
        vTaskDelay(pdMS_TO_TICKS(100));
    }
}

void audio_task(void *pvParameters)
{
    display_t msg;
    while (1)
    {
        xQueueReceive(QueuetoSpeaker, &msg, portMAX_DELAY);
        Speaker_Speak(GIF_infor_array[msg.gif_name].audio_path);
        vTaskDelay(pdMS_TO_TICKS(100));
    }
}
#endif

void task_manager()
{
    init();
#if ENABLE_TFT
    TFT_FillScreen(TFT_RED);
#endif
    SDcard_list("/sdcard", 0);
    vTaskDelay(pdMS_TO_TICKS(2000));
#if ENABLE_TFT
    QueuetoSpeaker = xQueueCreate(3, sizeof(display_t *));
    QueuetoTFT = xQueueCreate(5, sizeof(display_t));
    xTaskCreate(TFT_task, "TFT_task", 2048, NULL, 2, &TFT_task_handle);
    xTaskCreate(audio_task, "audio_task", 2048, NULL, 2, &audio_task_handle);
#endif
}

static void _app_update_display(int image_id, int gif_id)
{
#if ENABLE_TFT
    display_t msg;
    msg.image_name = image_id;
    msg.gif_name = gif_id;
    if (xQueueSend(QueuetoTFT, &msg, pdMS_TO_TICKS(100)) != pdTRUE)
    {
        ESP_LOGW(TAG, "TFT Queue full, dropped image request!");
    }
#else
    ESP_LOGI(TAG, "Display: image=%d, gif=%d (TFT disabled)", image_id, gif_id);
#endif
}

esp_err_t app_init(void)
{
    ESP_LOGI(TAG, "Starting Application...");

#if CONFIG_PM_ENABLE
    esp_pm_config_t pm_config = {
        .max_freq_mhz = 240,
        .min_freq_mhz = 80,
        .light_sleep_enable = false};
    ESP_ERROR_CHECK(esp_pm_configure(&pm_config));
    ESP_LOGI(TAG, "Auto Light Sleep ENABLED!");
#endif

    nvs_flash_init();
    app_button_config_t button_config = {
        .gpio_num = 34,
        .active_level = 0,
        .debounce_ms = 50,
        .long_press_ms = 2000};
    app_button_init(&button_config);
    app_button_set_long_press_cb(cb_btn_long);

    as608_config_t fp_config = {
        .uart_port = UART_NUM_2,
        .tx_pin = 17,
        .rx_pin = 16,
        .irq_pin = -1,
        .baud_rate = 115200};
    as608_service_init(&fp_config);

    wifi_manager_init();

    app_mdns_init("Attendance-Device", "attendance-device");

    _http_client_init();

    sync_service_init();
    sync_service_start();
    web_portal_init();

    s_evt_group = xEventGroupCreate();
    s_rfid_enroll_queue = xQueueCreate(1, 32 * sizeof(char));
    s_fp_enroll_queue = xQueueCreate(1, sizeof(uint16_t));
    task_manager();
    nfc_driver_config_t nfc_config = {
        .sda_io_num = 21,
        .scl_io_num = 22,
        .rst_io_num = 33,
        .irq_io_num = 32,
        .i2c_port_num = I2C_NUM_0};
    nfc_service_init(&nfc_config);
    // xTaskCreatePinnedToCore(task_rfid, "app_rfid", TASK_STACK_SIZE, NULL, 5, NULL, 1);
    // xTaskCreatePinnedToCore(task_finger, "app_finger", TASK_STACK_SIZE, NULL, 5, NULL, 1);

    return ESP_OK;
}

static int64_t convert_string_to_timestamp(const char *date_str)
{
    struct tm tm = {0};
    int year, month, day;

    if (sscanf(date_str, "%d-%d-%d", &year, &month, &day) == 3)
    {
        tm.tm_year = year - 1900;
        tm.tm_mon = month - 1;
        tm.tm_mday = day;
        tm.tm_isdst = -1;
        return (int64_t)mktime(&tm);
    }
    return 0;
}

esp_err_t app_user_enroll(const app_user_t *info, int type, app_res_t *out_res)
{
    memset(out_res, 0, sizeof(app_res_t));

    if (!info || strlen(info->student_id) == 0)
    {
        ESP_LOGE(TAG, "Enroll failed: Missing Student ID");
        return ESP_ERR_INVALID_ARG;
    }

    ESP_LOGI(TAG, ">>> REGISTER START: User=%s | Type=%s", info->name, (type == 0) ? "Finger" : "Card");

    esp_err_t err = ESP_FAIL;

    if (type == 0)
    {
        xEventGroupSetBits(s_evt_group, BIT_ENROLL_FINGER);
        uint16_t fid = 0;
        err = _step_scan_finger(&fid);
        xEventGroupClearBits(s_evt_group, BIT_ENROLL_RFID);
        if (err == ESP_OK)
        {
            out_res->finger_id = fid;
            ESP_LOGI(TAG, "Fingerprint enrolled successfully. ID: %d", fid);
        }
        else
        {
            ESP_LOGE(TAG, "Fingerprint enroll failed or timed out");
        }
    }
    else if (type == 1)
    {
        xEventGroupSetBits(s_evt_group, BIT_ENROLL_RFID);
        char uid[32] = {0};
        err = _step_scan_card(uid, sizeof(uid));
        xEventGroupClearBits(s_evt_group, BIT_ENROLL_RFID);
        if (err == ESP_OK)
        {
            strcpy(out_res->card_uid, uid);
            ESP_LOGI(TAG, "Card enrolled successfully. UID: %s", uid);
        }
        else
        {
            ESP_LOGE(TAG, "Card enroll failed or timed out");
        }
    }
    else
    {
        ESP_LOGE(TAG, "Unknown enroll type: %d", type);
        err = ESP_ERR_INVALID_ARG;
    }

    if (err != ESP_OK)
        return err;

    Student_Sheet_Object_t student_obj;
    memset(&student_obj, 0, sizeof(Student_Sheet_Object_t));

    strncpy(student_obj.student_id, info->student_id, sizeof(student_obj.student_id) - 1);
    strncpy(student_obj.name, info->name, sizeof(student_obj.name) - 1);
    strncpy(student_obj.clazz, info->class, sizeof(student_obj.clazz) - 1);
    student_obj.birthday = convert_string_to_timestamp(info->dob);
    student_obj.ismale = (strcasecmp(info->gender, "Male") == 0);

    if (type == 0)
        student_obj.finger_uid = out_res->finger_id;
    if (type == 1)
        strncpy(student_obj.card_uid, out_res->card_uid, sizeof(student_obj.card_uid) - 1);

    ESP_LOGI(TAG, "Saving User to SD Card...");

    esp_err_t err_sd = Sheet_Enroll(&student_obj);

    if (err_sd != ESP_OK)
    {
        ESP_LOGE(TAG, "Save to SD failed -> Rolling back sensor data...");
        if (type == 0)
            _rollback(out_res->finger_id);
        return ESP_FAIL;
    }

    sync_service_trigger_push();

    _app_update_display(REGISTER, -1);

    return ESP_OK;
}

esp_err_t app_update_from_cloud(void)
{
    char local_version[64] = "0";
    char *csv_data = NULL;
    size_t csv_len = 0;
    esp_err_t result = ESP_FAIL;
    nvs_handle_t nvs;

    // 1. LẤY VERSION HIỆN TẠI TỪ NVS
    if (nvs_open("app_storage", NVS_READONLY, &nvs) == ESP_OK)
    {
        size_t len = sizeof(local_version);
        if (nvs_get_str(nvs, "data_version", local_version, &len) != ESP_OK)
        {
            strcpy(local_version, "0");
        }
        nvs_close(nvs);
    }
    ESP_LOGI(TAG, "Checking update... Local Version: %s", local_version);

    // 2. GỌI HTTP REQUEST (SMART SYNC)
    esp_err_t err = http_client_fetch_csv_with_version(local_version, &csv_data, &csv_len);

    if (err != ESP_OK || csv_data == NULL)
    {
        ESP_LOGE(TAG, "Network Error or Empty Data");
        if (csv_data)
            free(csv_data);
        return ESP_FAIL;
    }

    // 3. KIỂM TRA PHẢN HỒI "NO_UPDATE"
    if (strncmp(csv_data, "NO_UPDATE", 9) == 0)
    {
        ESP_LOGI(TAG, "System is up-to-date. No action needed.");
        free(csv_data);
        _app_update_display(DATASYNCH, 1); // Báo thành công (vì không cần update cũng là thành công)
        return ESP_OK;
    }

    ESP_LOGI(TAG, "New data detected! Starting update process...");

// 4. CHUẨN BỊ SD CARD VÀ DANH SÁCH VÂN TAY CŨ
#define MAX_FINGER_IDS 300
    uint16_t old_finger_ids[MAX_FINGER_IDS] = {0};
    int old_count = 0;

    // Lấy danh sách ID vân tay đang có trong máy để lát so sánh xóa
    if (Sheet_List_Begin() == ESP_OK)
    {
        Student_Sheet_Object_t stu;
        while (Sheet_List_Next(&stu) == ESP_OK)
        {
            if (stu.finger_uid > 0 && old_count < MAX_FINGER_IDS)
            {
                old_finger_ids[old_count++] = stu.finger_uid;
            }
        }
        Sheet_List_End();
    }

    // Chuẩn bị file ghi mới
    if (Sheet_PrepareUpdate() != ESP_OK)
    {
        ESP_LOGW(TAG, "SD Card mounting retry...");
        SDcard_Unmount();
        vTaskDelay(pdMS_TO_TICKS(200));
        SDcard_Init();
        if (Sheet_PrepareUpdate() != ESP_OK)
        {
            ESP_LOGE(TAG, "FATAL: SD Card Error");
            free(csv_data);
            return ESP_FAIL;
        }
    }

    // 5. PARSE DỮ LIỆU (ID|Name|Dept|DOB|Gender|Finger|RFID)
    // Cấu trúc response:
    // Dòng 1: Version Mới
    // Dòng 2+: Data

    char *saveptr_line;
    char *line = strtok_r(csv_data, "\n", &saveptr_line); // Lấy dòng đầu tiên

    char new_server_version[64] = {0};
    int count = 0;
    uint16_t new_finger_ids[MAX_FINGER_IDS] = {0};

    // --- Xử lý dòng 1: Version ---
    if (line != NULL)
    {
        // Xóa ký tự xuống dòng \r nếu có
        size_t ln = strlen(line);
        if (ln > 0 && line[ln - 1] == '\r')
            line[ln - 1] = 0;

        strncpy(new_server_version, line, sizeof(new_server_version) - 1);
        ESP_LOGI(TAG, "Target Version: %s", new_server_version);

        // Chuyển sang dòng data tiếp theo
        line = strtok_r(NULL, "\n", &saveptr_line);
    }

    // --- Xử lý các dòng Data ---
    while (line != NULL)
    {
        // Cleanup dòng (\r)
        size_t len = strlen(line);
        if (len > 0 && line[len - 1] == '\r')
            line[--len] = 0;

        if (len < 2)
        { // Bỏ qua dòng trống
            line = strtok_r(NULL, "\n", &saveptr_line);
            continue;
        }

        Student_Sheet_Object_t stu = {0};

        // Dùng strsep để xử lý trường rỗng (vd: name||dept -> dept vẫn được nhận diện)
        // Lưu ý: strsep sẽ thay đổi con trỏ line_ptr
        char *line_ptr = line;
        char *token;
        int field_idx = 0;

        // Thứ tự: [0]ID | [1]Name | [2]Dept | [3]DOB | [4]Gender | [5]Finger | [6]RFID
        while ((token = strsep(&line_ptr, "|")) != NULL)
        {
            switch (field_idx)
            {
            case 0: // ID
                strncpy(stu.student_id, token, sizeof(stu.student_id) - 1);
                break;
            case 1: // Name
                strncpy(stu.name, token, sizeof(stu.name) - 1);
                break;
            case 2: // Department / Class
                strncpy(stu.clazz, token, sizeof(stu.clazz) - 1);
                break;
            case 3: // DOB (yyyy-mm-dd)
                if (strlen(token) > 5)
                    stu.birthday = convert_string_to_timestamp(token);
                break;
            case 4: // Gender
                if (strcasecmp(token, "Male") == 0)
                    stu.ismale = true;
                else
                    stu.ismale = false;
                break;
            case 5: // Finger ID (Có thể rỗng)
                if (strlen(token) > 0)
                {
                    stu.finger_uid = (uint16_t)atoi(token);
                    // Lưu vào danh sách ID mới để lát không bị xóa nhầm
                    if (stu.finger_uid > 0 && count < MAX_FINGER_IDS)
                    {
                        new_finger_ids[count] = stu.finger_uid;
                    }
                }
                else
                {
                    stu.finger_uid = 0; // Không có vân tay
                }
                break;
            case 6: // RFID (Có thể rỗng)
                if (strlen(token) > 0)
                {
                    strncpy(stu.card_uid, token, sizeof(stu.card_uid) - 1);
                }
                break;
            }
            field_idx++;
        }

        // Kiểm tra tính hợp lệ tối thiểu (Phải có ID)
        if (strlen(stu.student_id) > 0)
        {
            if (Sheet_WriteTempRecord(&stu) == ESP_OK)
            {
                count++;
            }
        }

        // Lấy dòng tiếp theo
        line = strtok_r(NULL, "\n", &saveptr_line);
    }

    // 6. XÓA VÂN TAY RÁC (Logic cũ giữ nguyên)
    int deleted_count = 0;
    for (int i = 0; i < old_count; i++)
    {
        bool still_exists = false;
        for (int j = 0; j < count; j++)
        {
            if (new_finger_ids[j] == old_finger_ids[i])
            {
                still_exists = true;
                break;
            }
        }
        if (!still_exists)
        {
            ESP_LOGW(TAG, "Deleting orphaned Finger ID: %d", old_finger_ids[i]);
            // Gọi hàm xóa vân tay của module cảm biến
            as608_service_delete_id(old_finger_ids[i], 1);
            deleted_count++;
            vTaskDelay(10 / portTICK_PERIOD_MS);
        }
    }
    if (deleted_count > 0)
        ESP_LOGI(TAG, "Removed %d old fingerprints", deleted_count);

    // 7. COMMIT FILE & UPDATE NVS
    if (count > 0 && Sheet_CommitUpdate() == ESP_OK)
    {
        ESP_LOGI(TAG, "Update Success! Total users: %d", count);

        // Lưu version mới
        if (strlen(new_server_version) > 0)
        {
            if (nvs_open("app_storage", NVS_READWRITE, &nvs) == ESP_OK)
            {
                nvs_set_str(nvs, "data_version", new_server_version);
                nvs_commit(nvs);
                nvs_close(nvs);
                ESP_LOGI(TAG, "NVS Updated to Ver: %s", new_server_version);
            }
        }
        result = ESP_OK;
    }
    else
    {
        if (count == 0)
            ESP_LOGW(TAG, "Downloaded list empty?");
        else
            ESP_LOGE(TAG, "SD Commit Failed");
        result = ESP_FAIL;
    }

    free(csv_data);
    _app_update_display(DATASYNCH, (result == ESP_OK) ? 1 : 0);
    return result;
}

esp_err_t app_user_delete(const char *student_id, int finger_id)
{
    ESP_LOGI(TAG, "Request DELETE User: %s (FID: %d)", student_id ? student_id : "N/A", finger_id);

    cJSON *root = cJSON_CreateObject();
    if (root == NULL)
        return ESP_ERR_NO_MEM;

    cJSON_AddStringToObject(root, "action", "delete");
    cJSON_AddStringToObject(root, "student_id", student_id ? student_id : "");
    cJSON_AddNumberToObject(root, "finger_id", finger_id);

    char *json_payload = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);

    if (json_payload == NULL)
        return ESP_ERR_NO_MEM;

    char rx_buf[256];
    memset(rx_buf, 0, sizeof(rx_buf));

    esp_err_t err = _http_client_post("delete", json_payload, rx_buf, sizeof(rx_buf));

    free(json_payload);

    bool server_confirmed = false;

    if (err == ESP_OK)
    {
        ESP_LOGI(TAG, "Server Response: %s", rx_buf);

        if (strstr(rx_buf, "success") != NULL || strstr(rx_buf, "Success") != NULL)
        {
            server_confirmed = true;
        }
        else
        {
            ESP_LOGE(TAG, "Server refused delete request. Reason: %s", rx_buf);
        }
    }
    else
    {
        ESP_LOGE(TAG, "Network Error during delete: %s", esp_err_to_name(err));
    }

    if (server_confirmed)
    {
        if (finger_id >= 0)
        {
            err = as608_service_delete_id((uint16_t)finger_id, 1);

            if (err == ESP_OK)
            {
                ESP_LOGI(TAG, "Local fingerprint ID %d deleted successfully.", finger_id);
            }
            else
            {

                ESP_LOGW(TAG, "Server deleted OK, but Local delete failed (Err: %s)", esp_err_to_name(err));
            }
        }
        return ESP_OK;
    }

    return ESP_FAIL;
}

esp_err_t app_user_update(const app_user_t *info)
{
    if (!info || strlen(info->student_id) == 0)
    {
        ESP_LOGE(TAG, "Update failed: Invalid User Info");
        return ESP_ERR_INVALID_ARG;
    }

    ESP_LOGI(TAG, "Request UPDATE User: %s - %s", info->student_id, info->name);

    cJSON *root = cJSON_CreateObject();
    if (root == NULL)
        return ESP_ERR_NO_MEM;

    cJSON_AddStringToObject(root, "action", "update");
    cJSON_AddStringToObject(root, "student_id", info->student_id);
    cJSON_AddStringToObject(root, "name", info->name);
    cJSON_AddStringToObject(root, "clazz", info->class);

    char *json_payload = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);

    if (json_payload == NULL)
        return ESP_ERR_NO_MEM;

    char rx_buf[256];
    memset(rx_buf, 0, sizeof(rx_buf));

    esp_err_t err = _http_client_post("update", json_payload, rx_buf, sizeof(rx_buf));

    free(json_payload);

    if (err == ESP_OK)
    {
        ESP_LOGI(TAG, "Server Response: %s", rx_buf);

        if (strstr(rx_buf, "success") != NULL || strstr(rx_buf, "Success") != NULL)
        {
            ESP_LOGI(TAG, "User info updated successfully on Server.");
            return ESP_OK;
        }
        else
        {
            ESP_LOGE(TAG, "Server refused update. Reason: %s", rx_buf);
            return ESP_FAIL;
        }
    }
    else
    {
        ESP_LOGE(TAG, "Update failed due to Network Error: %s", esp_err_to_name(err));
        return err;
    }
}

esp_err_t app_sync_logs_to_cloud(void)
{
    if (!wifi_manager_is_internet_connected())
    {
        ESP_LOGE(TAG, "Sync Aborted: No WiFi Connection");
        return ESP_FAIL;
    }

    ESP_LOGI(TAG, "Starting Sync Process...");

    esp_err_t err = Sheet_PostNewLog_Batch(http_client_post_logs_batch);

    if (err == ESP_OK)
    {
        ESP_LOGI(TAG, "Sync Logs Completed (Or file empty).");
    }
    else
    {
        ESP_LOGW(TAG, "Sync Logs Failed during process.");
    }

    return err;
}

static void timestamp_to_date_str(int64_t timestamp, char *out_str, size_t size)
{
    if (timestamp == 0)
    {
        if (size > 0)
            out_str[0] = '\0';
        return;
    }
    time_t raw_time = (time_t)timestamp;
    struct tm *timeinfo = localtime(&raw_time);
    if (timeinfo)
        strftime(out_str, size, "%Y-%m-%d", timeinfo);
    else if (size > 0)
        out_str[0] = '\0';
}

static esp_err_t _step_scan_finger(uint16_t *out_id)
{
    ESP_LOGI(TAG, "Step 1: Start Finger Enrollment (Timeout %dms)...", FP_ENROLL_TIMEOUT_MS);
    xQueueReset(s_fp_enroll_queue);
    uint16_t received_id = 0;
    uint16_t error_id = 0xFFFF;
    if (xQueueReceive(s_fp_enroll_queue, &received_id, pdMS_TO_TICKS(FP_ENROLL_TIMEOUT_MS)) == pdTRUE)
    {
        if (received_id == error_id)
        {
            ESP_LOGE(TAG, "Received Failure Signal from Task");
            return ESP_FAIL;
        }
        else
        {
            *out_id = received_id;
            return ESP_OK;
        }
    }
    else
    {
        ESP_LOGW(TAG, "Wait Timeout!");
        return ESP_ERR_TIMEOUT;
    }
}

static esp_err_t _step_scan_card(char *out_uid, size_t max_len)
{
    ESP_LOGI(TAG, "Step 2: Waiting for Card (Queue Mode)...");

    xQueueReset(s_rfid_enroll_queue);

    char rx_uid[32] = {0};
    char *error_msg = "ERROR";
    if (xQueueReceive(s_rfid_enroll_queue, rx_uid, pdMS_TO_TICKS(CARD_ENROLL_TIMEOUT_MS)) == pdTRUE)
    {
        if (strcmp(rx_uid, error_msg) == 0)
        {
            ESP_LOGE(TAG, "RFID Sensor Failed during enrollment");
            return ESP_FAIL;
        }
        else
        {
            ESP_LOGI(TAG, "Received UID from Queue: %s", rx_uid);
            strncpy(out_uid, rx_uid, max_len);
            return ESP_OK;
        }
    }
    else
    {
        ESP_LOGW(TAG, "Enroll Timeout: No card received.");
        return ESP_ERR_TIMEOUT;
    }
}

static esp_err_t _step_sync_server(const app_user_t *info, uint16_t fid, const char *uid)
{
    ESP_LOGI(TAG, "Step 3: Syncing data to Google App Script...");

    cJSON *root = cJSON_CreateObject();
    if (root == NULL)
        return ESP_ERR_NO_MEM;

    cJSON_AddStringToObject(root, "action", "enroll");
    cJSON_AddStringToObject(root, "student_id", info->student_id);
    cJSON_AddStringToObject(root, "name", info->name);
    cJSON_AddStringToObject(root, "clazz", info->class);
    cJSON_AddNumberToObject(root, "finger_id", fid);
    cJSON_AddStringToObject(root, "rfid_uid", uid);

    char *json_payload = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);

    if (json_payload == NULL)
        return ESP_ERR_NO_MEM;

    char rx_buf[256];
    memset(rx_buf, 0, sizeof(rx_buf));

    esp_err_t err = _http_client_post("enroll", json_payload, rx_buf, sizeof(rx_buf));

    if (err == ESP_OK)
    {
        ESP_LOGI(TAG, "Server Response: %s", rx_buf);
        if (strstr(rx_buf, "success") != NULL || strstr(rx_buf, "Success") != NULL)
        {
            ESP_LOGI(TAG, ">> Sync CONFIRMED by Server!");
            err = ESP_OK;
        }
        else
        {
            ESP_LOGE(TAG, "Server returned error message: %s", rx_buf);
            err = ESP_FAIL;
        }
    }
    else
    {
        ESP_LOGE(TAG, "HTTP Transport Failed: %s", esp_err_to_name(err));
    }

    free(json_payload);
    return err;
}

static void _rollback(uint16_t fid)
{
    ESP_LOGW(TAG, "Rollback triggered: Attempting to delete fingerprint ID %d...", fid);

    esp_err_t err = as608_service_delete_id(fid, 1);

    if (err == ESP_OK)
    {
        ESP_LOGI(TAG, "Rollback SUCCESS: ID %d removed from sensor.", fid);
    }
    else
    {
        ESP_LOGE(TAG, "Rollback FAILED: Could not delete ID %d. Error: %s",
                 fid, esp_err_to_name(err));
    }
}

static esp_err_t save_record(bool is_card, const char *card_uid, uint16_t finger_id)
{
    int64_t timestamp = (int64_t)time(NULL);

    if (!time_sync_is_valid())
    {
        ESP_LOGW(TAG, "Saving record with unsynced time (1970)");
    }

    // 1. Tìm kiếm student trong database
    Student_Sheet_Object_t student;
    memset(&student, 0, sizeof(Student_Sheet_Object_t));
    bool found = false;

    if (is_card)
    {
        strncpy(student.card_uid, card_uid, sizeof(student.card_uid) - 1);
        ESP_LOGI(TAG, "Searching student by Card UID: %s", card_uid);
    }
    else
    {
        student.finger_uid = finger_id;
        ESP_LOGI(TAG, "Searching student by Finger ID: %d", finger_id);
    }

    esp_err_t err = Sheet_Search(&student, &found);

    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "Database search failed: %s", esp_err_to_name(err));
        return err;
    }

    if (!found)
    {
        ESP_LOGW(TAG, "Student not found in database - Cannot log attendance");
        // _app_update_display(DENY, -1);
        return ESP_ERR_NOT_FOUND;
    }

    ESP_LOGI(TAG, "Student found: %.*s - %.*s",
             (int)sizeof(student.student_id), student.student_id,
             (int)sizeof(student.name), student.name);

    // 2. Lưu log xuống SD Card
    Log_Sheet_Object_t log_entry;
    log_entry.timestamp = timestamp;
    log_entry.student_data = student; // Copy toàn bộ thông tin student

    err = Sheet_LogCheckIn(&log_entry);

    if (err == ESP_OK)
    {
        ESP_LOGI(TAG, "✅ Check-in saved: %.*s | %.*s | TS: %lld",
                 (int)sizeof(student.student_id), student.student_id,
                 (int)sizeof(student.name), student.name,
                 timestamp);

        // _app_update_display(ACCESS, -1);
    }
    else
    {
        ESP_LOGE(TAG, "Save failed: %s", esp_err_to_name(err));
    }

    return err;
}

static void task_rfid(void *arg)
{
    ESP_LOGI(TAG, "RFID Task Started (Single Producer Mode)");

    nfc_tag_info_t tag;
    char uid_str[21];
    char *error_msg = "ERROR";

    while (1)
    {
        nfc_service_wake();
        esp_err_t ret = nfc_service_check_card(&tag, 10);
        nfc_service_sleep();
        if (ret == ESP_OK)
        {
            char *ptr = uid_str;
            for (int i = 0; i < tag.uid_len; i++)
            {
                ptr += sprintf(ptr, "%02X", tag.uid[i]);
            }

            ESP_LOGI(TAG, "Card Detected: %s", uid_str);

            EventBits_t bits = xEventGroupGetBits(s_evt_group);

            if (bits & BIT_ENROLL_RFID)
            {
                ESP_LOGI(TAG, "Enroll Mode: Sending UID to Queue...");
                xQueueOverwrite(s_rfid_enroll_queue, uid_str);
            }
            else
            {
                ESP_LOGI(TAG, "Attendance Mode: Processing...");
                save_record(true, uid_str, 0);
            }

            vTaskDelay(pdMS_TO_TICKS(2000));
        }
        vTaskDelay(pdMS_TO_TICKS(500));
    }
}

static void task_finger(void *arg)
{
    ESP_LOGI(TAG, "Fingerprint Attendance Task Started");
    as608_service_resume();
    uint16_t error_id = 0xFFFF;
    while (1)
    {
        esp_err_t ret = as608_service_scan(AS608_CHAR_BUFFER_1, portMAX_DELAY);
        if (ret == ESP_OK)
        {
            EventBits_t bits = xEventGroupGetBits(s_evt_group);
            if (bits & BIT_ENROLL_FINGER)
            {
                uint16_t target_id;
                if (as608_get_next_free_id(&target_id) != ESP_OK)
                {
                    ESP_LOGE(TAG, "Full memory or Error");
                    xQueueOverwrite(s_fp_enroll_queue, &error_id);
                }
                else
                {
                    if (as608_service_enroll(&target_id, FP_ENROLL_TIMEOUT_MS) == ESP_OK)
                    {
                        xQueueOverwrite(s_fp_enroll_queue, &target_id);
                    }
                    else
                    {
                        ESP_LOGW(TAG, "Enroll Failed in Task");
                        xQueueOverwrite(s_fp_enroll_queue, &error_id);
                    }
                }
            }
            else
            {
                as608_finger_data_t result;
                memset(&result, 0, sizeof(as608_finger_data_t));

                if (as608_service_search(&result, AS608_CHAR_BUFFER_1, 0) == ESP_OK)
                {
                    ESP_LOGI(TAG, ">> Finger Match! ID: %d (Score: %d)", result.id, result.score);
                    save_record(false, NULL, result.id);
                }
                else
                {
                    ESP_LOGW(TAG, "Finger detected but Not Matched");
                }
            }
        }
        else
        {
            ESP_LOGW(TAG, "Scan failed or Noise");
        }
        as608_service_resume();
        vTaskDelay(pdMS_TO_TICKS(100));
    }
}

static void cb_btn_long(void)
{
    if (web_portal_is_open())
        web_portal_close();
    else
        web_portal_open();
}