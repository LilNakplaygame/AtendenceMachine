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

#include "app_defs.h"
#include "nfc_service.h"
#include "as608_service.h"
#include "app_button.h"
#include "wifi_manager.h"
#include "app_mdns.h"
#include "http_client_.h"
#include "littlefs_loggers.h"
#include "sync_service.h"
#include "web_portal.h"
#include "time_sync.h"
#include "nvs_flash.h"
#include "Sheet.h"
#include "bsp_data_spi_bus.h"
#include "audio.h"
#include "TFT.h"

#include <stdio.h>

static const char *TAG = "APP";
#define TASK_STACK_SIZE 4096
#define FP_ENROLL_TIMEOUT_MS 10000
#define CARD_ENROLL_TIMEOUT_MS 15000
#define BIT_ENROLL_FINGER_MODE (1 << 0)
#define BIT_ENROLL_CARD_MODE (1 << 1)

bool interrupt = false;

EventGroupHandle_t s_evt_group;
QueueHandle_t s_rfid_enroll_queue = NULL;
QueueHandle_t s_fp_enroll_queue = NULL;
QueueHandle_t q_attendance = NULL;

static esp_err_t _step_scan_finger(uint16_t *out_id);
static esp_err_t _step_scan_card(char *out_uid, size_t max_len);
static esp_err_t _step_sync_server(const app_user_t *info, uint16_t fid, const char *uid);
static void _rollback(uint16_t fid);

static void task_rfid(void *arg);
static void task_finger(void *arg);
static void task_attendance(void *arg);
static void cb_btn_long(void);

TaskHandle_t TFT_task_handle = NULL;
TaskHandle_t audio_task_handle = NULL;
TaskHandle_t send_task_handle = NULL;

QueueHandle_t QueuetoTFT;
QueueHandle_t QueuetoSpeaker;

volatile int current_enroll_status = 0;
char async_message[64] = "";
static char async_student_id[32] = {0};
static char async_enroll_type[16] = {0};

bool has_new_request()
{
    return (uxQueueMessagesWaiting(QueuetoTFT) > 0);
}

void init()
{
    data_spi_bus_init();
    TFT_Init();
    W25Q_init();
    SDcard_Init();
    Sheet_Init();
    Speaker_Init();
    // Sheet_ClearAll();
}

void TFT_task(void *pvParameters)
{
    display_t *recv_display;
    // while (1)
    // {
    //     TFT_FillScreen(TFT_GREEN);
    //     TFT_ShowImageFromSD(DATASYNCH);
    //     vTaskDelay(pdMS_TO_TICKS(5000));
    // }
    while (1)
    {
        xQueueReceive(QueuetoTFT, (void *)&recv_display, portMAX_DELAY);
        ESP_LOGW(TAG, "START TFT");
        interrupt = false;
        TFT_Unsleep();
        if (recv_display != -1)
        {
            display_t *audio_display = (display_t *)malloc(sizeof(display_t));
            if (audio_display != NULL)
            {
                ESP_LOGW(TAG, "Gửi audio");
                memcpy(audio_display, recv_display, sizeof(display_t));
                xQueueSend(QueuetoSpeaker, &audio_display, 0);
            }
            else
            {
                ESP_LOGE(TAG, "Lỗi cạn RAM, không thể tạo copy cho Loa");
            }
        }
        if (recv_display->image_name == SCREENOFF)
        {
            // TFT_ShutDown();
            continue;
        }
        if (recv_display->image_name == SHOWINFO)
        {
            TFT_ShowStudentInfor(&(recv_display->student), recv_display->content);
            free(recv_display);
            vTaskDelay(pdMS_TO_TICKS(5000));
            // TFT_ShutDown();
            continue;
        }

        ESP_LOGW(TAG, "START image");
        printf("%d", recv_display->image_name);
        TFT_ShowImageFromSD(recv_display->image_name);
        ESP_LOGW(TAG, "END image");
        // Speaker_Speak(image_path_array[display->image_name].audio_path);
        TickType_t start_tick = xTaskGetTickCount();
        while (xTaskGetTickCount() - start_tick < pdMS_TO_TICKS(2000))
        {
            if (has_new_request())
            {
                interrupt = true;
                break;
            }
            vTaskDelay(pdMS_TO_TICKS(50));
        }
        if (interrupt)
            continue;

        if (recv_display->gif_name != -1)
        {

            for (int i = 0; i < 4; i++)
            {
                if (interrupt)
                    break;
                TFT_ShowGIFfromEEPROM(recv_display->gif_name);
            }
            TFT_ShutDown();
        }
        free(recv_display);
        vTaskDelay(pdMS_TO_TICKS(100));
    }
}

void audio_task(void *pvParameters)
{
    display_t *display_queue = (display_t *)malloc(sizeof(display_t));
    while (1)
    {
        if (xQueueReceive(QueuetoSpeaker, &display_queue, portMAX_DELAY))
        {
            ESP_LOGE(TAG, "audio_start");
            if (display_queue->gif_name != -1)
            {
                Speaker_Speak(GIF_infor_array[display_queue->gif_name].audio_path);
            }
            free(display_queue);
        }
        vTaskDelay(pdMS_TO_TICKS(100));
    }
}

void task_manager()
{
    init();
    TFT_FillScreen(TFT_RED);
    SDcard_list("/sdcard", 0);
    vTaskDelay(pdMS_TO_TICKS(2000));
    QueuetoSpeaker = xQueueCreate(3, sizeof(display_t *));
    QueuetoTFT = xQueueCreate(3, sizeof(display_t *));
    xTaskCreate(TFT_task, "TFT_task", 4096, NULL, 20, &TFT_task_handle);
    xTaskCreate(audio_task, "audio_task", 4096, NULL, 20, &audio_task_handle);
}

esp_err_t app_init(void)
{
    ESP_LOGI(TAG, "Starting Application...");

#if CONFIG_PM_ENABLE
    esp_pm_config_t pm_config = {
        .max_freq_mhz = 240,
        .min_freq_mhz = 80,
        .light_sleep_enable = true};
    ESP_ERROR_CHECK(esp_pm_configure(&pm_config));
    ESP_LOGI(TAG, "Auto Light Sleep ENABLED!");
#endif

    nvs_flash_init();
    littlefs_loggers_init();

    app_button_config_t button_config = {
        .gpio_num = BUTTON_GPIO_NUM,
        .active_level = BUTTON_ACTIVE_LEVEL,
        .debounce_ms = BUTTON_DEBOUNCE_MS,
        .long_press_ms = BUTTON_LONG_PRESS_MS};
    app_button_init(&button_config);
    app_button_set_long_press_cb(cb_btn_long);

    as608_config_t fp_config = {
        .uart_port = UART_NUM_2,
        .tx_pin = AS608_TX_GPIO_NUM,
        .rx_pin = AS608_RX_GPIO_NUM,
        .irq_pin = AS608_IRQ_GPIO_NUM,
        .baud_rate = AS608_BAUDRATE};
    as608_service_init(&fp_config);

    nfc_driver_config_t nfc_config = {
        .sda_io_num = 7,
        .scl_io_num = 15,
        .rst_io_num = 5,
        .irq_io_num = 6,
        .i2c_port_num = I2C_NUM_0};
    nfc_service_init(&nfc_config);

    wifi_manager_init();

    app_mdns_init("Attendance-Device", "attendance-device");

    _http_client_init();

    sync_service_init();
    sync_service_start();
    web_portal_init();

    s_evt_group = xEventGroupCreate();
    s_rfid_enroll_queue = xQueueCreate(1, 32 * sizeof(char));
    s_fp_enroll_queue = xQueueCreate(1, sizeof(uint16_t));
    q_attendance = xQueueCreate(10, sizeof(attendance_event_t));
    task_manager();
    xTaskCreatePinnedToCore(task_rfid, "app_rfid", TASK_STACK_SIZE, NULL, 15, NULL, 1);
    xTaskCreatePinnedToCore(task_finger, "app_finger", TASK_STACK_SIZE, NULL, 5, NULL, 1);
    xTaskCreatePinnedToCore(task_attendance, "app_attendance", 4096, NULL, 15, NULL, 0);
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

void app_update_display(IMAGE img_name, int gif_name, const Student_Sheet_Object_t *student_info, const char *msg)
{
    if (QueuetoTFT == NULL)
        return;

    display_t *new_display = (display_t *)malloc(sizeof(display_t));
    if (new_display == NULL)
    {
        ESP_LOGE(TAG, "Out of memory for TFT message");
        return;
    }

    new_display->image_name = img_name;
    new_display->gif_name = (GIF_name)gif_name;

    if (student_info != NULL)
    {
        new_display->student = *student_info;
    }
    else
    {
        memset(&new_display->student, 0, sizeof(Student_Sheet_Object_t));
    }

    if (msg != NULL)
    {
        strncpy(new_display->content, msg, sizeof(new_display->content) - 1);
        new_display->content[sizeof(new_display->content) - 1] = '\0';
    }
    else
    {
        new_display->content[0] = '\0';
    }

    if (xQueueSend(QueuetoTFT, &new_display, pdMS_TO_TICKS(100)) != pdPASS)
    {
        ESP_LOGW(TAG, "TFT Queue full, dropping message");
        free(new_display);
    }
}

esp_err_t app_user_enroll(const char *student_id, const char *enroll_type, app_res_t *out_res)
{
    memset(out_res, 0, sizeof(app_res_t));

    if (!student_id || strlen(student_id) == 0 || !enroll_type)
    {
        return ESP_ERR_INVALID_ARG;
    }

    ESP_LOGI(TAG, ">>> REGISTER START: ID %s, Type: %s", student_id, enroll_type);
    app_update_display(REGISTER, -1, NULL, "Place Finger/Card");
    Student_Sheet_Object_t current_student;
    memset(&current_student, 0, sizeof(Student_Sheet_Object_t));
    strncpy(current_student.student_id, student_id, sizeof(current_student.student_id) - 1);

    bool is_found = false;
    esp_err_t err_search = Sheet_Search(&current_student, &is_found);
    if (err_search != ESP_OK || !is_found)
    {
        ESP_LOGE(TAG, "Student ID %s not found in SD card!", student_id);
        return ESP_ERR_NOT_FOUND;
    }

    char uid[32] = {0};
    uint16_t fid = 0;

    if (strcmp(enroll_type, "card") == 0)
    {
        xEventGroupSetBits(s_evt_group, BIT_ENROLL_CARD_MODE);
        esp_err_t err_card = _step_scan_card(uid, sizeof(uid));
        xEventGroupClearBits(s_evt_group, BIT_ENROLL_CARD_MODE);

        if (err_card != ESP_OK)
        {
            ESP_LOGW(TAG, "Register cancelled: Card scan failed");
            return err_card;
        }
        strncpy(current_student.card_uid, uid, sizeof(current_student.card_uid) - 1);
        strcpy(out_res->card_uid, uid);
    }
    else if (strcmp(enroll_type, "finger") == 0)
    {
        xEventGroupSetBits(s_evt_group, BIT_ENROLL_FINGER_MODE);
        esp_err_t err_finger = _step_scan_finger(&fid);
        xEventGroupClearBits(s_evt_group, BIT_ENROLL_FINGER_MODE);

        if (err_finger != ESP_OK)
        {
            ESP_LOGW(TAG, "Register cancelled: Finger scan failed");
            return err_finger;
        }
        current_student.finger_uid = fid;
        out_res->finger_id = fid;
    }
    else
    {
        ESP_LOGE(TAG, "Invalid enroll type: %s", enroll_type);
        return ESP_ERR_INVALID_ARG;
    }

    ESP_LOGI(TAG, "Saving update to SD Card...");
    esp_err_t err_sd = Sheet_Update(&current_student);

    if (err_sd != ESP_OK)
    {
        ESP_LOGE(TAG, "Save to SD failed (Err: %d) -> Rolling back...", err_sd);
        if (strcmp(enroll_type, "finger") == 0)
        {
            _rollback(fid);
        }
        return ESP_FAIL;
    }

    ESP_LOGI(TAG, "<<< REGISTER DONE SUCCESSFULLY (Saved to SD)!");
    app_update_display(REGISTER, -1, NULL, "Enroll SUCCESS!");
    return ESP_OK;
}

static void enroll_async_worker_task(void *arg)
{
    app_res_t out_res;

    esp_err_t err = app_user_enroll(async_student_id, async_enroll_type, &out_res);

    if (err == ESP_OK)
    {
        current_enroll_status = 2;
        snprintf(async_message, sizeof(async_message), "Đăng ký thành công!");
    }
    else
    {
        current_enroll_status = 3;
        snprintf(async_message, sizeof(async_message), "Quét thất bại hoặc quá thời gian!");
    }
    vTaskDelete(NULL);
}

void app_trigger_enroll_async(const char *id, const char *type)
{
    current_enroll_status = 1;
    strncpy(async_student_id, id, sizeof(async_student_id) - 1);
    strncpy(async_enroll_type, type, sizeof(async_enroll_type) - 1);

    xTaskCreate(enroll_async_worker_task, "enroll_worker", 4096, NULL, 5, NULL);
}

esp_err_t app_user_delete(const char *student_id, int finger_id)
{
    ESP_LOGI(TAG, "Request LOCAL DELETE User: %s (FID: %d)", student_id ? student_id : "N/A", finger_id);

    if (student_id == NULL || strlen(student_id) == 0)
    {
        ESP_LOGE(TAG, "Invalid student_id for delete");
        return ESP_ERR_INVALID_ARG;
    }

    Student_Sheet_Object_t target_student;
    memset(&target_student, 0, sizeof(Student_Sheet_Object_t));
    strncpy(target_student.student_id, student_id, sizeof(target_student.student_id) - 1);

    esp_err_t err_sd = Sheet_Delete(&target_student);
    if (err_sd != ESP_OK)
    {
        ESP_LOGE(TAG, "Failed to delete student %s from SD Card", student_id);
        return ESP_FAIL;
    }

    ESP_LOGI(TAG, "Student %s deleted from SD Card successfully.", student_id);

    if (finger_id >= 0)
    {
        esp_err_t err_fp = as608_service_delete_id((uint16_t)finger_id, 1);
        if (err_fp == ESP_OK)
        {
            ESP_LOGI(TAG, "Local fingerprint ID %d deleted successfully.", finger_id);
        }
        else
        {
            ESP_LOGW(TAG, "SD deleted OK, but AS608 delete failed (Err: %s)", esp_err_to_name(err_fp));
        }
    }
    return ESP_OK;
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

esp_err_t app_user_list(char *buffer, size_t max_len)
{
    if (buffer == NULL || max_len == 0)
        return ESP_ERR_INVALID_ARG;

    memset(buffer, 0, max_len);
    strcpy(buffer, "[");

    size_t current_len = 1;
    bool first = true;

    Student_Sheet_Object_t stu;

    if (Sheet_List_Begin() != ESP_OK)
    {
        strcat(buffer, "]");
        return ESP_OK;
    }

    while (Sheet_List_Next(&stu) == ESP_OK)
    {

        if (current_len + 300 > max_len)
            break;

        if (!first)
        {
            strcat(buffer, ",");
            current_len++;
        }
        first = false;

        char date_str[16] = {0};
        timestamp_to_date_str(stu.birthday, date_str, sizeof(date_str));

        char *gender_str = stu.ismale ? "Male" : "Female";

        char entry[300];
        int len = snprintf(entry, sizeof(entry),
                           "{\"student_id\":\"%.*s\",\"name\":\"%.*s\",\"class\":\"%.*s\",\"dob\":\"%s\",\"gender\":\"%s\",\"finger_id\":%u}",
                           (int)sizeof(stu.student_id), stu.student_id,
                           (int)sizeof(stu.name), stu.name,
                           (int)sizeof(stu.clazz), stu.clazz,
                           date_str,
                           gender_str,
                           stu.finger_uid);

        strcat(buffer, entry);
        current_len += len;
    }

    Sheet_List_End();

    strcat(buffer, "]");
    return ESP_OK;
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

    esp_err_t err = _http_client_post("sync", json_payload, rx_buf, sizeof(rx_buf));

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

static void Check_In(display_t *display, Student_Sheet_Object_t *student)
{
    bool is_found = false;
    esp_err_t err = Sheet_Search(student, &is_found);
    if (err != ESP_OK || !is_found)
    {
        display->image_name = DENY;
        display->gif_name = (GIF_name)-1;
        return;
    }

    display->image_name = ACCESS;
    display->gif_name = (GIF_name)-1;
    time_t now = time(NULL);
    Log_Sheet_Object_t log = {
        .timestamp = now,
        .student_data = *student};
    Sheet_LogCheckIn(&log);
    struct tm current_time;
    localtime_r(&now, &current_time);

    time_t birth_t = (time_t)student->birthday;
    struct tm birth_time;
    localtime_r(&birth_t, &birth_time);

    if (current_time.tm_mday == birth_time.tm_mday &&
        current_time.tm_mon == birth_time.tm_mon)
    {
        display->gif_name = GIF_HAPPYBIRTHDAY;
        return;
    }
    if (current_time.tm_mday == 20 && current_time.tm_mon + 1 == 11)
    {
        display->gif_name = GIF_20_11;
        return;
    }

    if (!student->ismale)
    {
        if (current_time.tm_mday == 8 && current_time.tm_mon + 1 == 3)
        {
            display->gif_name = GIF_8_3;
            return;
        }

        if (current_time.tm_mday == 20 && current_time.tm_mon + 1 == 10)
        {
            display->gif_name = GIF_20_10;
            return;
        }
    }
}

static esp_err_t save_record(bool is_card, const char *card_uid, uint16_t finger_id, Student_Sheet_Object_t *out_student)
{
    int64_t timestamp = (int64_t)time(NULL);
    bool found = false;

    memset(out_student, 0, sizeof(Student_Sheet_Object_t));
    if (is_card)
    {
        strncpy(out_student->card_uid, card_uid, sizeof(out_student->card_uid) - 1);
    }
    else
    {
        out_student->finger_uid = finger_id;
    }

    esp_err_t err = Sheet_Search(out_student, &found);
    if (err != ESP_OK)
        return err;
    if (!found)
        return ESP_ERR_NOT_FOUND;

    Log_Sheet_Object_t log_entry;
    log_entry.timestamp = timestamp;
    log_entry.student_data = *out_student;

    err = Sheet_LogCheckIn(&log_entry);

    return err;
}

static void task_attendance(void *arg)
{
    ESP_LOGI(TAG, "Attendance Management Task Started");
    attendance_event_t evt;
    Student_Sheet_Object_t student_info;

    while (1)
    {
        if (xQueueReceive(q_attendance, &evt, portMAX_DELAY) == pdPASS)
        {
            esp_err_t ret;
            if (evt.type == RFID)
            {
                ESP_LOGI(TAG, "Processing RFID Card: %s", evt.card_uid);
                ret = save_record(true, evt.card_uid, 0, &student_info);
            }
            else
            {
                ESP_LOGI(TAG, "Processing Fingerprint ID: %d", evt.finger_id);
                ret = save_record(false, NULL, evt.finger_id, &student_info);
            }

            if (ret == ESP_OK)
            {
                app_update_display(ACCESS, GIF_HAPPYBIRTHDAY, &student_info, "Welcome!");
            }
            else if (ret == ESP_ERR_NOT_FOUND)
            {
                app_update_display(DENY, -1, NULL, "Access Denied!");
            }
            else
            {
                ESP_LOGE(TAG, "Database/SD Card Error!");
                app_update_display(DENY, -1, NULL, "System Error!");
            }
        }
    }
}

static void task_rfid(void *arg)
{
    ESP_LOGI(TAG, "RFID Task Started (Single Producer Mode)");

    nfc_tag_info_t tag;
    char uid_str[21];

    TickType_t last_activity_time = xTaskGetTickCount();
    const TickType_t IDLE_TIMEOUT_TICKS = pdMS_TO_TICKS(30000);
    bool is_sleeping = false;
    nfc_service_wake();
    while (1)
    {
        if (is_sleeping)
        {
            nfc_service_wake();
            is_sleeping = false;
        }

        esp_err_t ret = nfc_service_check_card(&tag, 1000);

        if (ret == ESP_OK)
        {
            last_activity_time = xTaskGetTickCount();
            char *ptr = uid_str;
            for (int i = 0; i < tag.uid_len; i++)
            {
                ptr += sprintf(ptr, "%02X", tag.uid[i]);
            }
            ESP_LOGI(TAG, "Card Detected: %s", uid_str);
            EventBits_t bits = xEventGroupGetBits(s_evt_group);

            if (bits & BIT_ENROLL_CARD_MODE)
            {
                ESP_LOGI(TAG, "Enroll Mode: Sending UID to Queue...");
                xQueueOverwrite(s_rfid_enroll_queue, uid_str);
            }
            else
            {
                ESP_LOGI(TAG, "Attendance Mode: Pushing to Queue...");
                attendance_event_t new_event;
                new_event.type = RFID;
                strncpy(new_event.card_uid, uid_str, sizeof(new_event.card_uid));
                xQueueSend(q_attendance, &new_event, 0);
            }
            vTaskDelay(pdMS_TO_TICKS(2000));
        }

        else if (ret == ESP_ERR_NOT_FOUND || ret == ESP_ERR_TIMEOUT)
        {
            if ((xTaskGetTickCount() - last_activity_time) > IDLE_TIMEOUT_TICKS)
            {
                // ESP_LOGI(TAG, "Idle for 30s. Entering Deep Sleep to save power...");
                nfc_service_sleep();
                is_sleeping = true;
                vTaskDelay(pdMS_TO_TICKS(1000));
            }
            else
            {
                vTaskDelay(pdMS_TO_TICKS(10));
            }
        }
        else
        {
            ESP_LOGE(TAG, "NFC Read Error: %s", esp_err_to_name(ret));
            vTaskDelay(pdMS_TO_TICKS(100));
        }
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
            if (bits & BIT_ENROLL_FINGER_MODE)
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
                    ESP_LOGI(TAG, "Finger Match! Pushing to Queue...");
                    attendance_event_t new_event;
                    new_event.type = FINGER;
                    new_event.finger_id = result.id;

                    xQueueSend(q_attendance, &new_event, 0);
                }
                else
                {
                    ESP_LOGW(TAG, "Finger detected but Not Matched");

                    attendance_event_t err_event;
                    err_event.type = FINGER;
                    err_event.finger_id = 0xFFFF;
                    xQueueSend(q_attendance, &err_event, 0);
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