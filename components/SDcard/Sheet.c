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
#include <dirent.h>

const char *SERIAL_NUMBER = "AM000";
static const char *TAG = "SHEET";

#define DIR_SHEETS "/sdcard/sheets"
#define DIR_LOGS "/sdcard/logs"

static const char *USER_SHEET_PATH = "/sdcard/sheets/usr.bin";
static const char *TEMP_USER_SHEET_PATH = "/sdcard/sheets/usr_t.bin";
static const char *UNSYNC_LOG_PATH = "/sdcard/sheets/unsync.bin";

const size_t USER_SIZE = sizeof(User_Sheet_Object_t);

esp_err_t Sheet_Init_Folders(void)
{
    SDCard_Lock();
    struct stat st = {0};

    // Kiểm tra và tạo thư mục chứa Database
    if (stat(DIR_SHEETS, &st) == -1)
    {
        mkdir(DIR_SHEETS, 0777);
        ESP_LOGI(TAG, "Da tao thu muc: %s", DIR_SHEETS);
    }

    // Kiểm tra và tạo thư mục chứa Log điểm danh
    if (stat(DIR_LOGS, &st) == -1)
    {
        mkdir(DIR_LOGS, 0777);
        ESP_LOGI(TAG, "Da tao thu muc: %s", DIR_LOGS);
    }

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

// ======================================================================
// 1. GHI LOG THEO THÁNG (FILE TÊN ĐỘNG)
// ======================================================================
esp_err_t Sheet_LogCSV_Dynamic(const char *file_name, const char *time_str, const User_Sheet_Object_t *user)
{
    char full_path[64];
    // Tự động ghép nối đường dẫn: /sdcard/logs/ + L_2605.csv
    snprintf(full_path, sizeof(full_path), "%s/%s", DIR_LOGS, file_name);

    SDCard_Lock();

    FILE *f = fopen(full_path, "a");
    if (f == NULL)
    {
        ESP_LOGE(TAG, "Loi tao file thang %s. errno: %d", full_path, errno);
        SDcard_Unlock();
        return ESP_FAIL;
    }

    fseek(f, 0, SEEK_END);
    if (ftell(f) == 0)
    {
        fprintf(f, "\xEF\xBB\xBF"); // BOM UTF-8
        fprintf(f, "Time,User ID,Full Name,Department\n");
    }

    fprintf(f, "%s,%s,%s,%s\n", time_str, user->user_id, user->name, user->department);

    fclose(f);
    SDcard_Unlock();
    return ESP_OK;
}
// ======================================================================
// 2. GHI VÀO HÀNG ĐỢI OFFLINE (LƯU BINARY ĐỂ ĐỌC CHO NHANH)
// ======================================================================

esp_err_t Sheet_LogUnsynced(const log_msg_t *log_entry)
{
    SDCard_Lock();
    FILE *f = fopen(UNSYNC_LOG_PATH, "ab");
    if (!f)
    {
        ESP_LOGE(TAG, "Loi mo file unsync.bin");
        SDcard_Unlock();
        return ESP_FAIL;
    }
    fwrite(log_entry, sizeof(log_msg_t), 1, f);
    fclose(f);
    SDcard_Unlock();
    ESP_LOGI(TAG, "Da luu ban ghi Offline cho ID: %s", log_entry->user_data.user_id);
    return ESP_OK;
}

void Sheet_ClearUnsynced()
{
    SDCard_Lock();
    unlink(UNSYNC_LOG_PATH);
    SDcard_Unlock();
}

esp_err_t Sheet_GetLogFileList(char *json_buf, size_t max_len)
{
    if (!json_buf)
        return ESP_ERR_INVALID_ARG;

    SDCard_Lock();
    DIR *dir = opendir(DIR_LOGS);
    if (!dir)
    {
        ESP_LOGE(TAG, "Khong the mo thu muc: %s", DIR_LOGS);
        SDcard_Unlock();
        snprintf(json_buf, max_len, "[]");
        return ESP_FAIL;
    }

    size_t offset = snprintf(json_buf, max_len, "[");
    bool is_first = true;
    struct dirent *entry;

    ESP_LOGI(TAG, "--- DANG QUET THU MUC %s ---", DIR_LOGS);

    // Quét từng file trong thư mục
    while ((entry = readdir(dir)) != NULL)
    {
        ESP_LOGI(TAG, "Tim thay file trong the SD: '%s'", entry->d_name);

        // BỘ LỌC NỚI LỎNG: Chỉ cần bắt đầu bằng 'L_' hoặc 'l_' là lấy ngay!
        if ((entry->d_name[0] == 'L' || entry->d_name[0] == 'l') && entry->d_name[1] == '_')
        {
            int written = snprintf(json_buf + offset, max_len - offset,
                                   "%s\"%s\"", is_first ? "" : ",", entry->d_name);

            if (written > 0 && offset + written < max_len)
            {
                offset += written;
                is_first = false;
            }
            else
            {
                break; // Hết dung lượng chuỗi
            }
        }
    }

    closedir(dir);
    SDcard_Unlock();

    snprintf(json_buf + offset, max_len - offset, "]");

    ESP_LOGI(TAG, "CHUI JSON GUI VE WEB: %s", json_buf);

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

esp_err_t Sheet_StreamFileToHTTP(httpd_req_t *req, const char *filename)
{
    char filepath[64];
    snprintf(filepath, sizeof(filepath), "/sdcard/logs/%s", filename);

    SDCard_Lock();
    FILE *f = fopen(filepath, "r");
    if (!f)
    {
        SDcard_Unlock();
        httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "Khong tim thay file");
        return ESP_FAIL;
    }

    // Set Header
    httpd_resp_set_type(req, "text/csv");
    char disposition[64];
    snprintf(disposition, sizeof(disposition), "attachment; filename=\"%s\"", filename);
    httpd_resp_set_hdr(req, "Content-Disposition", disposition);

    // Bơm dữ liệu (Chunking)
    char chunk[1024];
    size_t chunk_size;
    while ((chunk_size = fread(chunk, 1, sizeof(chunk), f)) > 0)
    {
        if (httpd_resp_send_chunk(req, chunk, chunk_size) != ESP_OK)
            break;
    }

    fclose(f);
    SDcard_Unlock();

    httpd_resp_send_chunk(req, NULL, 0); // Báo kết thúc
    return ESP_OK;
}

esp_err_t Sheet_ViewLogAsJSON(httpd_req_t *req, const char *filename)
{
    char filepath[64];
    snprintf(filepath, sizeof(filepath), "/sdcard/logs/%s", filename);

    long start_pos = SDcard_GetOffsetOfLastLines(filepath, 50);

    SDCard_Lock();
    FILE *f = fopen(filepath, "r");
    if (!f)
    {
        SDcard_Unlock();
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, "[]");
        return ESP_OK;
    }

    fseek(f, start_pos, SEEK_SET);
    httpd_resp_set_type(req, "application/json; charset=utf-8");
    httpd_resp_send_chunk(req, "[", 1);

    char line[128];
    bool is_first = true;

    if (start_pos > 0)
        fgets(line, sizeof(line), f);
    else
        fgets(line, sizeof(line), f); // Bỏ qua Header

    while (fgets(line, sizeof(line), f))
    {
        line[strcspn(line, "\r\n")] = 0;
        char *time = strtok(line, ",");
        char *id = strtok(NULL, ",");
        char *name = strtok(NULL, ",");
        char *dept = strtok(NULL, ",");

        if (time && id && name && dept)
        {
            char json_item[256];
            int len = snprintf(json_item, sizeof(json_item),
                               "%s{\"time\":\"%s\",\"id\":\"%s\",\"name\":\"%s\",\"department\":\"%s\"}",
                               is_first ? "" : ",", time, id, name, dept);
            httpd_resp_send_chunk(req, json_item, len);
            is_first = false;
        }
    }

    fclose(f);
    SDcard_Unlock();

    httpd_resp_send_chunk(req, "]", 1);
    httpd_resp_send_chunk(req, NULL, 0);
    return ESP_OK;
}

esp_err_t Sheet_DeleteAllUsers(void)
{
    SDCard_Lock(); // Khóa thẻ nhớ lại

    // Thử xóa file usr.bin
    if (unlink(USER_SHEET_PATH) == 0)
    {
        ESP_LOGI(TAG, ">>> FACTORY RESET: Đã xóa sạch toàn bộ Database người dùng! <<<");
        SDcard_Unlock();
        return ESP_OK;
    }
    else
    {
        // Nếu lỗi do file chưa từng tồn tại (chưa có ai đăng ký) thì vẫn coi như là sạch
        if (errno == ENOENT)
        {
            ESP_LOGW(TAG, "Database đang trống sẵn rồi bồ ơi, không có gì để xóa.");
            SDcard_Unlock();
            return ESP_OK;
        }

        ESP_LOGE(TAG, "Lỗi không thể xóa file database! Mã lỗi errno: %d", errno);
        SDcard_Unlock();
        return ESP_FAIL;
    }
}