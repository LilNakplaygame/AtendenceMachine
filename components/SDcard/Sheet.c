#include <stdio.h>
#include <string.h>
#include <sys/unistd.h>
#include <sys/stat.h>
#include "esp_log.h"
#include "esp_check.h"
#include "Sheet.h"
#include "cJSON.h"
#include "SDcard.h"
#include <errno.h>

const char *SERIAL_NUMBER = "AM000";
static const char *TAG = "SHEET";

static const char *USER_SHEET_PATH = "/sdcard/sheets/usr.bin";
static const char *TEMP_USER_SHEET_PATH = "/sdcard/sheets/usr_t.bin";
static const char *NEW_ACTION_SHEET_PATH = "/sdcard/sheets/new.bin";
static const char *LOG_SHEET_PATH = "/sdcard/sheets/log.bin";

const size_t USER_SIZE = sizeof(User_Sheet_Object_t);
const size_t ACT_SIZE = sizeof(Action_Log_Object_t);
const size_t LOG_SIZE = sizeof(Log_Sheet_Object_t);

esp_err_t Sheet_ClearAll()
{
    SDCard_Lock();
    unlink(USER_SHEET_PATH);
    unlink(TEMP_USER_SHEET_PATH);
    unlink(NEW_ACTION_SHEET_PATH);
    unlink(LOG_SHEET_PATH);
    SDcard_Unlock();
    return ESP_OK;
}

esp_err_t Sheet_Enroll(User_Sheet_Object_t *user)
{
    SDCard_Lock();
    FILE *f = fopen(USER_SHEET_PATH, "ab");
    if (!f)
    {
        SDcard_Unlock();
        return ESP_FAIL;
    }

    fwrite(user, USER_SIZE, 1, f);
    fclose(f);

    struct tm bd;
    localtime_r(&user->birthday, &bd);
    ESP_LOGI(TAG, "Enroll success: ID %.*s, Name %.*s",
             (int)sizeof(user->user_id), user->user_id,
             (int)sizeof(user->name), user->name);
    SDcard_Unlock();
    return ESP_OK;
}

esp_err_t Sheet_Search(User_Sheet_Object_t *user)
{
    SDCard_Lock();

    FILE *f = fopen(USER_SHEET_PATH, "rb");
    if (!f)
    {
        SDcard_Unlock();
        return ESP_FAIL;
    }

    User_Sheet_Object_t temp;

    bool check_id = (user->user_id[0] != '\0');
    bool check_finger = (user->finger_uid != 0xFFFF);
    bool check_card = (user->card_uid[0] != '\0');

    // Quét toàn bộ file
    while (fread(&temp, USER_SIZE, 1, f) == 1)
    {
        bool is_match = false;

        if (check_id && (strncmp(temp.user_id, user->user_id, sizeof(temp.user_id)) == 0))
            is_match = true;

        else if (check_finger && (temp.finger_uid == user->finger_uid))
            is_match = true;

        else if (check_card && (strncmp(temp.card_uid, user->card_uid, sizeof(temp.card_uid)) == 0))
            is_match = true;

        // Nếu TÌM THẤY
        if (is_match)
        {
            temp.user_id[sizeof(temp.user_id) - 1] = '\0';
            temp.name[sizeof(temp.name) - 1] = '\0';
            temp.department[sizeof(temp.department) - 1] = '\0';

            *user = temp; // Đắp data về

            fclose(f);
            SDcard_Unlock();
            return ESP_OK; // << TRẢ VỀ ESP_OK NGAY TẠI ĐÂY
        }
    }

    // Nếu vòng lặp chạy xong mà không thấy ai khớp
    fclose(f);
    SDcard_Unlock();

    return ESP_ERR_NOT_FOUND; // << BÁO KHÔNG TÌM THẤY NGƯỜI NÀY
}

esp_err_t Sheet_Delete(User_Sheet_Object_t *user)
{
    SDCard_Lock();
    FILE *f_src = fopen(USER_SHEET_PATH, "rb");
    if (!f_src)
    {
        SDcard_Unlock();
        return ESP_FAIL;
    }
    FILE *f_dst = fopen(TEMP_USER_SHEET_PATH, "wb");
    if (!f_dst)
    {
        fclose(f_src);
        SDcard_Unlock();
        return ESP_FAIL;
    }

    User_Sheet_Object_t temp;
    bool found = false;

    while (fread(&temp, USER_SIZE, 1, f_src) == 1)
    {
        // Nếu khớp ID thì BỎ QUA (không chép sang file tạm -> tức là Xóa)
        if (strncmp(temp.user_id, user->user_id, sizeof(temp.user_id)) == 0)
        {
            found = true;
            continue;
        }
        // Người khác thì chép giữ lại
        fwrite(&temp, USER_SIZE, 1, f_dst);
    }

    fclose(f_src);
    fclose(f_dst);

    if (found)
    {
        unlink(USER_SHEET_PATH);
        if (rename(TEMP_USER_SHEET_PATH, USER_SHEET_PATH) != 0)
        {
            ESP_LOGE(TAG, "Rename failed");
            SDcard_Unlock();
            return ESP_FAIL;
        }
    }
    else
    {
        unlink(TEMP_USER_SHEET_PATH);
    }
    SDcard_Unlock();
    return ESP_OK;
}

esp_err_t Sheet_Update(User_Sheet_Object_t *user)
{
    SDCard_Lock();
    FILE *f_src = fopen(USER_SHEET_PATH, "rb");
    if (!f_src)
    {
        SDcard_Unlock();
        return ESP_FAIL;
    }
    FILE *f_dst = fopen(TEMP_USER_SHEET_PATH, "wb");
    if (!f_dst)
    {
        fclose(f_src);
        SDcard_Unlock();
        return ESP_FAIL;
    }

    User_Sheet_Object_t temp;
    bool found = false;

    while (fread(&temp, USER_SIZE, 1, f_src) == 1)
    {
        if (strncmp(temp.user_id, user->user_id, sizeof(temp.user_id)) == 0)
        {
            found = true;
            fwrite(user, USER_SIZE, 1, f_dst);
            ESP_LOGI(TAG, "Update success: %.*s", (int)sizeof(user->user_id), user->user_id);
        }
        else
        {
            fwrite(&temp, USER_SIZE, 1, f_dst);
        }
    }

    fclose(f_src);
    fclose(f_dst);

    if (found)
    {
        unlink(USER_SHEET_PATH);
        rename(TEMP_USER_SHEET_PATH, USER_SHEET_PATH);
    }
    else
    {
        unlink(TEMP_USER_SHEET_PATH);
    }
    SDcard_Unlock();
    return ESP_OK;
}

esp_err_t Sheet_LogCheckIn(Log_Sheet_Object_t *log_entry)
{
    SDCard_Lock();
    FILE *f = fopen(LOG_SHEET_PATH, "ab");
    if (!f)
    {
        SDcard_Unlock();
        return ESP_FAIL;
    }
    fwrite(log_entry, LOG_SIZE, 1, f);
    fclose(f);
    SDcard_Unlock();
    return ESP_OK;
}

esp_err_t Sheet_LogCSV(const log_msg_t *log_entry)
{
    const char *LOG_FILE_PATH = "/sdcard/attendance_log.csv";

    SDCard_Lock();

    // Mở file chế độ "a" (Tự động nối tiếp, tự động tạo mới nếu chưa có)
    FILE *f = fopen(LOG_FILE_PATH, "a");

    if (f == NULL)
    {
        ESP_LOGE("SHEET", "Lỗi mở file thẻ SD. errno: %d (%s)", errno, strerror(errno));
        SDcard_Unlock();
        return ESP_FAIL;
    }

    // Đưa con trỏ đọc về cuối file để kiểm tra kích thước
    fseek(f, 0, SEEK_END);

    // NẾU FILE TRỐNG RỖNG (= 0 bytes) -> CHẮC CHẮN LÀ FILE MỚI TẠO!
    if (ftell(f) == 0)
    {
        // Ghi chữ ký BOM và Dòng tiêu đề ngay lập tức
        fprintf(f, "\xEF\xBB\xBF");
        fprintf(f, "Time,User ID,Full Name,Department\n");
    }

    // Ghi dữ liệu điểm danh thực tế
    fprintf(f, "%s,%s,%s,%s\n",
            log_entry->time_str,
            log_entry->user_data.user_id,
            log_entry->user_data.name,
            log_entry->user_data.department);

    fclose(f);
    SDcard_Unlock();
    return ESP_OK;
}

esp_err_t Sheet_List_GetChunk(uint32_t start_index, uint16_t request_count, User_Sheet_Object_t *out_users, uint16_t *out_actual_count)
{
    *out_actual_count = 0; // Reset bộ đếm

    SDCard_Lock(); // KHÓA MUTEX (Chỉ khóa trong tích tắc)

    FILE *f = fopen(USER_SHEET_PATH, "rb");
    if (!f)
    {
        SDcard_Unlock();
        return ESP_FAIL;
    }

    // Nhảy con trỏ file đến đúng vị trí bắt đầu
    if (fseek(f, start_index * USER_SIZE, SEEK_SET) != 0)
    {
        fclose(f);
        SDcard_Unlock();
        return ESP_FAIL;
    }

    // Đọc một phát lấy nguyên một cụm (chunk) vào RAM
    // fread sẽ tự động trả về số lượng item nó thực tế đọc được
    *out_actual_count = fread(out_users, USER_SIZE, request_count, f);

    fclose(f);
    SDcard_Unlock(); // MỞ KHÓA NGAY LẬP TỨC

    return ESP_OK;
}