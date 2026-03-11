#include <stdio.h>
#include <string.h>
#include <sys/unistd.h>
#include <sys/stat.h>
#include "esp_log.h"
#include "esp_check.h"
#include "Sheet.h"
#include "cJSON.h"
const char *SERIAL_NUMBER = "AM000";

static const char *TAG = "SHEET";

static const char *STUDENT_SHEET_PATH = "/sdcard/sheets/stu.bin";
static const char *TEMP_STUDENT_SHEET_PATH = "/sdcard/sheets/stu_t.bin";
static const char *NEW_ACTION_SHEET_PATH = "/sdcard/sheets/new.bin";
static const char *LOG_SHEET_PATH = "/sdcard/sheets/log.bin";

const size_t STU_SIZE = sizeof(Student_Sheet_Object_t);
const size_t ACT_SIZE = sizeof(Action_Log_Object_t);
const size_t LOG_SIZE = sizeof(Log_Sheet_Object_t);

static FILE *f_iterator = NULL;

static SemaphoreHandle_t s_sheet_mutex = NULL;

void Sheet_Init(void)
{
    if (s_sheet_mutex == NULL)
    {
        s_sheet_mutex = xSemaphoreCreateMutex();
    }
}

esp_err_t Sheet_ClearAll()
{
    if (s_sheet_mutex)
        xSemaphoreTake(s_sheet_mutex, portMAX_DELAY);
    unlink(STUDENT_SHEET_PATH);
    unlink(TEMP_STUDENT_SHEET_PATH);
    unlink(NEW_ACTION_SHEET_PATH);
    unlink(LOG_SHEET_PATH);
    if (s_sheet_mutex)
        xSemaphoreGive(s_sheet_mutex);
    return ESP_OK;
}

esp_err_t Sheet_Enroll(Student_Sheet_Object_t *student)
{
    if (s_sheet_mutex)
        xSemaphoreTake(s_sheet_mutex, portMAX_DELAY);
    FILE *f = fopen(STUDENT_SHEET_PATH, "ab");
    if (!f)
    {
        if (s_sheet_mutex)
            xSemaphoreGive(s_sheet_mutex); // Nhả khóa nếu lỗi
        return ESP_FAIL;
    }
    fwrite(student, STU_SIZE, 1, f);
    fclose(f);

    struct tm bd;
    localtime_r(&student->birthday, &bd);
    ESP_LOGI(TAG, "Enroll success: ID %.*s, Name %.*s",
             (int)sizeof(student->student_id), student->student_id,
             (int)sizeof(student->name), student->name);
    if (s_sheet_mutex)
        xSemaphoreGive(s_sheet_mutex); // LÀM XONG PHẢI NHẢ KHÓA
    return ESP_OK;
}

esp_err_t Sheet_Search(Student_Sheet_Object_t *student, bool *result)
{
    if (s_sheet_mutex)
        xSemaphoreTake(s_sheet_mutex, portMAX_DELAY);
    *result = false;
    FILE *f = fopen(STUDENT_SHEET_PATH, "rb");
    if (!f)
    {
        if (s_sheet_mutex)
            xSemaphoreGive(s_sheet_mutex);
        return ESP_ERR_NOT_FOUND;
    }
    Student_Sheet_Object_t temp;

    bool check_id = (student->student_id[0] != '\0');
    bool check_finger = (student->finger_uid > 0);
    bool check_card = (student->card_uid[0] != '\0');

    while (fread(&temp, STU_SIZE, 1, f) == 1)
    {
        bool is_match = false;

        // So sánh ID (MỚI THÊM)
        if (check_id && (strncmp(temp.student_id, student->student_id, sizeof(temp.student_id)) == 0))
        {
            is_match = true;
        }

        // So sánh Vân tay
        if (!is_match && check_finger && (temp.finger_uid == student->finger_uid))
        {
            is_match = true;
        }

        // So sánh Thẻ từ
        if (!is_match && check_card && (strncmp(temp.card_uid, student->card_uid, sizeof(temp.card_uid)) == 0))
        {
            is_match = true;
        }

        if (is_match)
        {
            *result = true;
            temp.student_id[sizeof(temp.student_id) - 1] = '\0';
            temp.name[sizeof(temp.name) - 1] = '\0';
            temp.clazz[sizeof(temp.clazz) - 1] = '\0';

            *student = temp; // Đắp ngược data đầy đủ về biến gốc
            break;
        }
    }

    fclose(f);
    if (s_sheet_mutex)
        xSemaphoreGive(s_sheet_mutex);
    return ESP_OK;
}

esp_err_t Sheet_Delete(Student_Sheet_Object_t *student)
{
    if (s_sheet_mutex)
        xSemaphoreTake(s_sheet_mutex, portMAX_DELAY);
    FILE *f_src = fopen(STUDENT_SHEET_PATH, "rb");
    if (!f_src)
    {
        if (s_sheet_mutex)
            xSemaphoreGive(s_sheet_mutex);
        return ESP_FAIL;
    }
    FILE *f_dst = fopen(TEMP_STUDENT_SHEET_PATH, "wb");
    if (!f_dst)
    {
        fclose(f_src);
        if (s_sheet_mutex)
            xSemaphoreGive(s_sheet_mutex);
        return ESP_FAIL;
    }

    Student_Sheet_Object_t temp;
    bool found = false;

    while (fread(&temp, STU_SIZE, 1, f_src) == 1)
    {
        // Nếu khớp ID thì BỎ QUA (không chép sang file tạm -> tức là Xóa)
        if (strncmp(temp.student_id, student->student_id, sizeof(temp.student_id)) == 0)
        {
            found = true;
            continue;
        }
        // Người khác thì chép giữ lại
        fwrite(&temp, STU_SIZE, 1, f_dst);
    }

    fclose(f_src);
    fclose(f_dst);

    if (found)
    {
        unlink(STUDENT_SHEET_PATH);
        if (rename(TEMP_STUDENT_SHEET_PATH, STUDENT_SHEET_PATH) != 0)
        {
            ESP_LOGE(TAG, "Rename failed");
            if (s_sheet_mutex)
                xSemaphoreGive(s_sheet_mutex);
            return ESP_FAIL;
        }
    }
    else
    {
        unlink(TEMP_STUDENT_SHEET_PATH);
    }
    if (s_sheet_mutex)
        xSemaphoreGive(s_sheet_mutex);
    return ESP_OK;
}

esp_err_t Sheet_Update(Student_Sheet_Object_t *student)
{
    if (s_sheet_mutex)
        xSemaphoreTake(s_sheet_mutex, portMAX_DELAY);
    FILE *f_src = fopen(STUDENT_SHEET_PATH, "rb");
    if (!f_src)
    {
        if (s_sheet_mutex)
            xSemaphoreGive(s_sheet_mutex);
        return ESP_FAIL;
    }
    FILE *f_dst = fopen(TEMP_STUDENT_SHEET_PATH, "wb");
    if (!f_dst)
    {
        fclose(f_src);
        if (s_sheet_mutex)
            xSemaphoreGive(s_sheet_mutex);
        return ESP_FAIL;
    }

    Student_Sheet_Object_t temp;
    bool found = false;

    while (fread(&temp, STU_SIZE, 1, f_src) == 1)
    {
        if (strncmp(temp.student_id, student->student_id, sizeof(temp.student_id)) == 0)
        {
            found = true;
            fwrite(student, STU_SIZE, 1, f_dst);
            ESP_LOGI(TAG, "Update success: %.*s", (int)sizeof(student->student_id), student->student_id);
        }
        else
        {
            fwrite(&temp, STU_SIZE, 1, f_dst);
        }
    }

    fclose(f_src);
    fclose(f_dst);

    if (found)
    {
        unlink(STUDENT_SHEET_PATH);
        rename(TEMP_STUDENT_SHEET_PATH, STUDENT_SHEET_PATH);
    }
    else
    {
        unlink(TEMP_STUDENT_SHEET_PATH);
    }
    if (s_sheet_mutex)
        xSemaphoreGive(s_sheet_mutex);
    return ESP_OK;
}

esp_err_t Sheet_LogCheckIn(Log_Sheet_Object_t *log_entry)
{
    if (s_sheet_mutex)
        xSemaphoreTake(s_sheet_mutex, portMAX_DELAY);
    FILE *f = fopen(LOG_SHEET_PATH, "ab");
    if (!f)
    {
        if (s_sheet_mutex)
            xSemaphoreGive(s_sheet_mutex);
        return ESP_FAIL;
    }
    fwrite(log_entry, sizeof(Log_Sheet_Object_t), 1, f);
    fclose(f);
    if (s_sheet_mutex)
        xSemaphoreGive(s_sheet_mutex);
    return ESP_OK;
}

esp_err_t Sheet_PostNewAction(bool (*post)(char *))
{
    FILE *f = fopen(NEW_ACTION_SHEET_PATH, "rb");
    if (f == NULL)
    {
        return ESP_FAIL;
    }

    char post_data[512];
    Action_Log_Object_t temp;
    bool sync_success = true;

    while (fread(&temp, ACT_SIZE, 1, f) == 1)
    {
        int len = 0;

        switch (temp.action_type)
        {
        case DELETE_ACTION:
            len = snprintf(post_data, sizeof(post_data),
                           "{\"serial\":\"%s\",\"action\":\"delete\", \"mssv\":\"%.*s\"}",
                           SERIAL_NUMBER, (int)sizeof(temp.student_data.student_id), temp.student_data.student_id);
            break;

        case UPDATE_ACTION:
        case ENROLL_ACTION:
        {
            const char *action_str = (temp.action_type == ENROLL_ACTION) ? "enroll" : "update";

            len = snprintf(post_data, sizeof(post_data),
                           "{\"serial\":\"%s\",\"action\":\"%s\", \"mssv\":\"%.*s\", \"name\":\"%.*s\", \"class\":\"%.*s\", \"finger_id\":\"%u\", \"rfid_uid\":\"%.*s\", \"birthday\":\"%lld\", \"ismale\":\"%d\"}",
                           SERIAL_NUMBER, action_str,
                           (int)sizeof(temp.student_data.student_id), temp.student_data.student_id,
                           (int)sizeof(temp.student_data.name), temp.student_data.name,
                           (int)sizeof(temp.student_data.clazz), temp.student_data.clazz,
                           temp.student_data.finger_uid,
                           (int)sizeof(temp.student_data.card_uid), temp.student_data.card_uid,
                           temp.student_data.birthday, temp.student_data.ismale);
            break;
        }
        default:
            continue;
        }
        if (len > 0)
        {
            if (post(post_data) == false)
            {
                sync_success = false;
                break;
            }
        }
    }
    fclose(f);
    if (sync_success)
    {
        unlink(NEW_ACTION_SHEET_PATH);
        return ESP_OK;
    }
    else
    {
        return ESP_FAIL;
    }
}

esp_err_t Sheet_PostNewLog(bool (*post)(char *))
{
    FILE *f = fopen(LOG_SHEET_PATH, "rb");
    if (f == NULL)
    {
        return ESP_OK;
    }

    char post_data[512];
    Log_Sheet_Object_t temp;
    bool sync_success = true;

    while (fread(&temp, LOG_SIZE, 1, f) == 1)
    {
        int len = 0;
        len = snprintf(post_data, sizeof(post_data),
                       "{\"serial\":\"%s\",\"action\":\"log\",\"time\":\"%lld\",\"member_id\":\"%.*s\",\"name\":\"%.*s\"}",
                       SERIAL_NUMBER,
                       temp.timestamp,
                       sizeof(temp.student_data.student_id), temp.student_data.student_id,
                       sizeof(temp.student_data.name), temp.student_data.name);
        if (len > 0)
        {
            if (post(post_data) == false)
            {
                sync_success = false;
                break;
            }
        }
    }
    fclose(f);
    if (sync_success)
    {
        unlink(LOG_SHEET_PATH);
        return ESP_OK;
    }
    else
    {
        return ESP_FAIL;
    }
}

esp_err_t Sheet_List_Begin(void)
{
    if (s_sheet_mutex)
        xSemaphoreTake(s_sheet_mutex, portMAX_DELAY);
    if (f_iterator != NULL)
        fclose(f_iterator);

    f_iterator = fopen(STUDENT_SHEET_PATH, "rb");
    if (f_iterator == NULL)
    {
        if (s_sheet_mutex)
            xSemaphoreGive(s_sheet_mutex);
        return ESP_FAIL;
    }
    return ESP_OK;
}

esp_err_t Sheet_List_Next(Student_Sheet_Object_t *out_student)
{
    if (f_iterator == NULL)
        return ESP_FAIL;

    if (fread(out_student, STU_SIZE, 1, f_iterator) == 1)
    {
        return ESP_OK;
    }

    return ESP_FAIL;
}

void Sheet_List_End(void)
{
    if (f_iterator != NULL)
    {
        fclose(f_iterator);
        f_iterator = NULL;
    }
    if (s_sheet_mutex)
        xSemaphoreGive(s_sheet_mutex);
}