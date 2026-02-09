#include <stdio.h>
#include <string.h>
#include <sys/unistd.h>
#include <sys/stat.h>
#include "esp_log.h"
#include "esp_check.h"
#include "Sheet.h"
#include "cJSON.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include <errno.h>

static const char *TAG = "SHEET";

// Thư mục viết hoa SHEETS
static const char *STUDENT_SHEET_PATH = "/sdcard/SHEETS/STU.BIN";

// File tạm: Đổi tên ngắn lại (TMP.BIN) để tránh lỗi Long Filename
static const char *TEMP_STUDENT_SHEET_PATH = "/sdcard/SHEETS/TMP.BIN";

static const char *NEW_ACTION_SHEET_PATH = "/sdcard/SHEETS/NEW.BIN";
static const char *LOG_SHEET_PATH = "/sdcard/SHEETS/LOG.BIN";

// File gửi: Đổi tên ngắn lại (LOG_S.BIN)
static const char *LOG_SENDING_PATH = "/sdcard/SHEETS/LOG_S.BIN";

const size_t STU_SIZE = sizeof(Student_Sheet_Object_t);
const size_t ACT_SIZE = sizeof(Action_Log_Object_t);
const size_t LOG_SIZE = sizeof(Log_Sheet_Object_t);

// --- GLOBALS ---
static SemaphoreHandle_t s_sheet_mutex = NULL;
static FILE *f_iterator = NULL;
static FILE *f_temp_update = NULL; // [QUAN TRỌNG] Biến giữ file mở để ghi nhanh

// --- OPTIMIZATION BUFFER ---
#define SD_WRITE_BUFFER_SIZE 4096 // [QUAN TRỌNG] Buffer 4KB
static char s_write_buffer[SD_WRITE_BUFFER_SIZE];

static bool _lock()
{
    if (!s_sheet_mutex)
        return false;
    return xSemaphoreTake(s_sheet_mutex, pdMS_TO_TICKS(2000)) == pdTRUE;
}

static void _unlock()
{
    if (s_sheet_mutex)
        xSemaphoreGive(s_sheet_mutex);
}

void Sheet_Init_Mutex(void)
{
    if (s_sheet_mutex == NULL)
    {
        s_sheet_mutex = xSemaphoreCreateRecursiveMutex();
    }
}

// --- CLEANUP FUNCTIONS ---
esp_err_t Sheet_ClearStuDB(void)
{
    if (!_lock())
        return ESP_ERR_TIMEOUT;
    unlink(STUDENT_SHEET_PATH);
    unlink(TEMP_STUDENT_SHEET_PATH);
    unlink(NEW_ACTION_SHEET_PATH);
    _unlock();
    return ESP_OK;
}

esp_err_t Sheet_ClearLogs(void)
{
    if (!_lock())
        return ESP_ERR_TIMEOUT;
    unlink(LOG_SHEET_PATH);
    unlink(LOG_SENDING_PATH);
    _unlock();
    return ESP_OK;
}

esp_err_t Sheet_FactoryReset(void)
{
    if (!_lock())
        return ESP_ERR_TIMEOUT;
    unlink(STUDENT_SHEET_PATH);
    unlink(TEMP_STUDENT_SHEET_PATH);
    unlink(NEW_ACTION_SHEET_PATH);
    unlink(LOG_SHEET_PATH);
    unlink(LOG_SENDING_PATH);
    _unlock();
    return ESP_OK;
}

esp_err_t Sheet_PrepareUpdate(void)
{
    if (!_lock())
        return ESP_ERR_TIMEOUT;

    if (f_temp_update != NULL)
    {
        fclose(f_temp_update);
        f_temp_update = NULL;
    }

    // 1. Tạo thư mục IN HOA nếu chưa có
    struct stat st = {0};
    if (stat("/sdcard/SHEETS", &st) == -1)
    {
        mkdir("/sdcard/SHEETS", 0775);
    }

    // 2. Xóa file cũ
    unlink(TEMP_STUDENT_SHEET_PATH);

    // 3. Mở file (Dùng biến đường dẫn mới đã sửa ở trên)
    f_temp_update = fopen(TEMP_STUDENT_SHEET_PATH, "wb");

    if (f_temp_update == NULL)
    {
        _unlock();
        ESP_LOGE(TAG, "ERROR: Cannot open %s", TEMP_STUDENT_SHEET_PATH);
        return ESP_FAIL;
    }

    setvbuf(f_temp_update, s_write_buffer, _IOFBF, SD_WRITE_BUFFER_SIZE);

    ESP_LOGI(TAG, "Temp file opened: %s", TEMP_STUDENT_SHEET_PATH);
    _unlock();
    return ESP_OK;
}

esp_err_t Sheet_WriteTempRecord(Student_Sheet_Object_t *student)
{
    if (!_lock())
        return ESP_ERR_TIMEOUT;

    if (f_temp_update == NULL)
    {
        _unlock();
        ESP_LOGE(TAG, "Temp file not opened! Call PrepareUpdate first.");
        return ESP_FAIL;
    }

    // Ghi thẳng vào file đang mở (không fopen/fclose lại)
    size_t written = fwrite(student, STU_SIZE, 1, f_temp_update);

    _unlock();

    if (written != 1)
        return ESP_FAIL;
    return ESP_OK;
}

esp_err_t Sheet_CommitUpdate(void)
{
    if (!_lock())
        return ESP_ERR_TIMEOUT;

    // Đóng file để lưu dữ liệu từ RAM xuống thẻ nhớ
    if (f_temp_update != NULL)
    {
        fflush(f_temp_update);
        fclose(f_temp_update);
        f_temp_update = NULL;
    }

    unlink(STUDENT_SHEET_PATH);

    if (rename(TEMP_STUDENT_SHEET_PATH, STUDENT_SHEET_PATH) != 0)
    {
        _unlock();
        ESP_LOGE(TAG, "Atomic swap failed!");
        return ESP_FAIL;
    }

    unlink(NEW_ACTION_SHEET_PATH);
    _unlock();
    ESP_LOGI(TAG, "Atomic update committed successfully");
    return ESP_OK;
}

void Sheet_CancelUpdate(void)
{
    if (_lock())
    {
        if (f_temp_update != NULL)
        {
            fclose(f_temp_update);
            f_temp_update = NULL;
        }
        unlink(TEMP_STUDENT_SHEET_PATH);
        _unlock();
    }
}

// ============================================================
//   CÁC HÀM CŨ (GIỮ NGUYÊN)
// ============================================================

esp_err_t Sheet_Enroll(Student_Sheet_Object_t *student)
{
    if (!_lock())
        return ESP_ERR_TIMEOUT;

    Student_Sheet_Object_t temp;
    FILE *f_check = fopen(STUDENT_SHEET_PATH, "rb");
    bool exists = false;

    if (f_check)
    {
        while (fread(&temp, STU_SIZE, 1, f_check) == 1)
        {
            if (strncmp(temp.student_id, student->student_id, sizeof(temp.student_id)) == 0)
            {
                exists = true;
                if (student->finger_uid == 0 && temp.finger_uid > 0)
                    student->finger_uid = temp.finger_uid;
                if (student->card_uid[0] == 0 && temp.card_uid[0] != 0)
                    strncpy(student->card_uid, temp.card_uid, sizeof(student->card_uid));
                break;
            }
        }
        fclose(f_check);
    }

    if (exists)
    {
        _unlock();
        return Sheet_Update(student);
    }
    else
    {
        FILE *f = fopen(STUDENT_SHEET_PATH, "ab");
        if (!f)
        {
            _unlock();
            return ESP_FAIL;
        }
        fwrite(student, STU_SIZE, 1, f);
        fclose(f);

        FILE *f_act = fopen(NEW_ACTION_SHEET_PATH, "ab");
        if (f_act)
        {
            Action_Log_Object_t act;
            act.action_type = ENROLL_ACTION;
            act.student_data = *student;
            fwrite(&act, ACT_SIZE, 1, f_act);
            fclose(f_act);
        }
        _unlock();
        return ESP_OK;
    }
}

esp_err_t Sheet_Search(Student_Sheet_Object_t *student, bool *result)
{
    if (!_lock())
        return ESP_ERR_TIMEOUT;
    *result = false;
    FILE *f = fopen(STUDENT_SHEET_PATH, "rb");
    if (!f)
    {
        _unlock();
        return ESP_ERR_NOT_FOUND;
    }

    Student_Sheet_Object_t temp;
    bool check_finger = (student->finger_uid > 0);
    bool check_card = (student->card_uid[0] != '\0');

    while (fread(&temp, STU_SIZE, 1, f) == 1)
    {
        bool is_match = false;
        if (check_finger && (temp.finger_uid == student->finger_uid))
            is_match = true;
        if (!is_match && check_card)
        {
            if (strncmp(temp.card_uid, student->card_uid, sizeof(temp.card_uid)) == 0)
                is_match = true;
        }
        if (is_match)
        {
            *result = true;
            *student = temp;
            break;
        }
    }
    fclose(f);
    _unlock();
    return ESP_OK;
}

esp_err_t Sheet_Delete(Student_Sheet_Object_t *student)
{
    if (!_lock())
        return ESP_ERR_TIMEOUT;

    FILE *f_src = fopen(STUDENT_SHEET_PATH, "rb");
    if (!f_src)
    {
        _unlock();
        return ESP_FAIL;
    }
    FILE *f_dst = fopen(TEMP_STUDENT_SHEET_PATH, "wb");
    if (!f_dst)
    {
        fclose(f_src);
        _unlock();
        return ESP_FAIL;
    }
    FILE *f_act = fopen(NEW_ACTION_SHEET_PATH, "ab");

    Student_Sheet_Object_t temp;
    bool found = false;

    while (fread(&temp, STU_SIZE, 1, f_src) == 1)
    {
        if (strncmp(temp.student_id, student->student_id, sizeof(temp.student_id)) == 0)
        {
            found = true;
            if (f_act)
            {
                Action_Log_Object_t act;
                act.action_type = DELETE_ACTION;
                act.student_data = temp;
                fwrite(&act, ACT_SIZE, 1, f_act);
            }
            continue;
        }
        fwrite(&temp, STU_SIZE, 1, f_dst);
    }
    fclose(f_src);
    fclose(f_dst);
    if (f_act)
        fclose(f_act);

    if (found)
    {
        unlink(STUDENT_SHEET_PATH);
        rename(TEMP_STUDENT_SHEET_PATH, STUDENT_SHEET_PATH);
    }
    else
    {
        unlink(TEMP_STUDENT_SHEET_PATH);
    }
    _unlock();
    return ESP_OK;
}

esp_err_t Sheet_Update(Student_Sheet_Object_t *student)
{
    if (!_lock())
        return ESP_ERR_TIMEOUT;

    FILE *f_src = fopen(STUDENT_SHEET_PATH, "rb");
    if (!f_src)
    {
        _unlock();
        return ESP_FAIL;
    }
    FILE *f_dst = fopen(TEMP_STUDENT_SHEET_PATH, "wb");
    if (!f_dst)
    {
        fclose(f_src);
        _unlock();
        return ESP_FAIL;
    }
    FILE *f_act = fopen(NEW_ACTION_SHEET_PATH, "ab");

    Student_Sheet_Object_t temp;
    bool found = false;

    while (fread(&temp, STU_SIZE, 1, f_src) == 1)
    {
        if (strncmp(temp.student_id, student->student_id, sizeof(temp.student_id)) == 0)
        {
            found = true;
            if (f_act)
            {
                Action_Log_Object_t act;
                act.action_type = UPDATE_ACTION;
                act.student_data = *student;
                fwrite(&act, ACT_SIZE, 1, f_act);
            }
            fwrite(student, STU_SIZE, 1, f_dst);
        }
        else
        {
            fwrite(&temp, STU_SIZE, 1, f_dst);
        }
    }
    fclose(f_src);
    fclose(f_dst);
    if (f_act)
        fclose(f_act);

    if (found)
    {
        unlink(STUDENT_SHEET_PATH);
        rename(TEMP_STUDENT_SHEET_PATH, STUDENT_SHEET_PATH);
    }
    else
    {
        unlink(TEMP_STUDENT_SHEET_PATH);
    }
    _unlock();
    return ESP_OK;
}

esp_err_t Sheet_LogCheckIn(Log_Sheet_Object_t *log_entry)
{
    if (!_lock())
        return ESP_ERR_TIMEOUT;
    FILE *f = fopen(LOG_SHEET_PATH, "ab");
    if (!f)
    {
        _unlock();
        return ESP_FAIL;
    }
    fwrite(log_entry, sizeof(Log_Sheet_Object_t), 1, f);
    fclose(f);
    _unlock();
    return ESP_OK;
}

esp_err_t Sheet_PostNewAction(bool (*post)(char *))
{
    if (!_lock())
        return ESP_ERR_TIMEOUT;
    FILE *f = fopen(NEW_ACTION_SHEET_PATH, "rb");
    if (f == NULL)
    {
        _unlock();
        return ESP_FAIL;
    }

    char post_data[512];
    Action_Log_Object_t temp;
    bool sync_success = true;

    while (fread(&temp, ACT_SIZE, 1, f) == 1)
    {
        int len = 0;
        // Logic tạo JSON... (Rút gọn cho ngắn, bạn giữ nguyên logic cũ cũng đc)
        // ... (Giống code cũ)
        if (temp.action_type == DELETE_ACTION)
        {
            len = snprintf(post_data, sizeof(post_data), "{\"mssv\":\"%.*s\"}",
                           (int)sizeof(temp.student_data.student_id), temp.student_data.student_id);
        }
        else
        {
            len = snprintf(post_data, sizeof(post_data),
                           "{\"mssv\":\"%.*s\", \"name\":\"%.*s\", \"class\":\"%.*s\", \"finger_id\":%u, \"rfid_uid\":\"%.*s\", \"birthday\":\"%lld\", \"ismale\":%d}",
                           (int)sizeof(temp.student_data.student_id), temp.student_data.student_id,
                           (int)sizeof(temp.student_data.name), temp.student_data.name,
                           (int)sizeof(temp.student_data.clazz), temp.student_data.clazz,
                           temp.student_data.finger_uid,
                           (int)sizeof(temp.student_data.card_uid), temp.student_data.card_uid,
                           temp.student_data.birthday, temp.student_data.ismale);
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
    _unlock();
    if (sync_success)
    {
        unlink(NEW_ACTION_SHEET_PATH);
        return ESP_OK;
    }
    return ESP_FAIL;
}

esp_err_t Sheet_PostNewLog_Batch(bool (*post_batch)(const char *, size_t))
{
    if (!_lock())
        return ESP_ERR_TIMEOUT;

    struct stat st;
    if (stat(LOG_SHEET_PATH, &st) != 0 || st.st_size == 0)
    {
        _unlock();
        return ESP_OK;
    }

    unlink(LOG_SENDING_PATH);
    if (rename(LOG_SHEET_PATH, LOG_SENDING_PATH) != 0)
    {
        _unlock();
        return ESP_FAIL;
    }
    _unlock();

    FILE *f = fopen(LOG_SENDING_PATH, "rb");
    if (!f)
        return ESP_FAIL;

    size_t buffer_size = 4096;
    char *csv_buffer = calloc(1, buffer_size);
    if (!csv_buffer)
    {
        fclose(f);
        return ESP_ERR_NO_MEM;
    }

    Log_Sheet_Object_t temp;
    bool process_status = true;

    while (true)
    {
        int offset = 0;
        int count = 0;
        while (fread(&temp, LOG_SIZE, 1, f) == 1)
        {
            if (offset >= buffer_size - 200)
            {
                fseek(f, -((long)LOG_SIZE), SEEK_CUR);
                break;
            }
            if (count > 0)
                csv_buffer[offset++] = '\n';
            offset += snprintf(csv_buffer + offset, buffer_size - offset,
                               "%lld|%.*s|%.*s",
                               temp.timestamp,
                               (int)sizeof(temp.student_data.student_id), temp.student_data.student_id,
                               (int)sizeof(temp.student_data.name), temp.student_data.name);
            count++;
        }

        if (count == 0)
            break;

        if (!post_batch(csv_buffer, offset))
        {
            process_status = false;
            break;
        }
        memset(csv_buffer, 0, buffer_size);
    }

    free(csv_buffer);
    fclose(f);

    if (process_status)
    {
        unlink(LOG_SENDING_PATH);
        return ESP_OK;
    }
    return ESP_FAIL;
}

esp_err_t Sheet_List_Begin(void)
{
    if (!_lock())
        return ESP_ERR_TIMEOUT;
    if (f_iterator != NULL)
        fclose(f_iterator);

    f_iterator = fopen(STUDENT_SHEET_PATH, "rb");
    if (f_iterator == NULL)
    {
        _unlock();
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
    _unlock();
}