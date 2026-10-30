#include <stdio.h>
#include <string.h>
#include <sys/unistd.h>
#include <sys/stat.h>
#include <errno.h>
#include <dirent.h>
#include "esp_log.h"
#include "esp_check.h"
#include "esp_http_server.h" // SỬA LỖI: Thêm thư viện HTTP để nhận diện httpd_req_t
#include "Sheet.h"
#include "cJSON.h"
#include "SDcard.h"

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
    if (stat(DIR_SHEETS, &st) == -1)
        mkdir(DIR_SHEETS, 0777);
    if (stat(DIR_LOGS, &st) == -1)
        mkdir(DIR_LOGS, 0777);
    if (stat("/sdcard/sheets/fp", &st) == -1)
        mkdir("/sdcard/sheets/fp", 0777);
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
    SDcard_Unlock();
    ESP_LOGI(TAG, "Enroll success ID: %s", user->user_id);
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

    while (fread(&temp, USER_SIZE, 1, f) == 1)
    {
        bool is_match = false;
        if (check_id && (strncmp(temp.user_id, user->user_id, sizeof(temp.user_id)) == 0))
            is_match = true;
        // 👇👇 CẬP NHẬT Ở ĐÂY: Quét trúng Ngón 1 HOẶC Ngón 2 đều tính là khớp
        else if (check_finger && (temp.finger_uid == user->finger_uid || temp.finger_uid_2 == user->finger_uid))
            is_match = true;
        else if (check_card && (strncmp(temp.card_uid, user->card_uid, sizeof(temp.card_uid)) == 0))
            is_match = true;

        if (is_match)
        {
            temp.user_id[sizeof(temp.user_id) - 1] = '\0';
            temp.name[sizeof(temp.name) - 1] = '\0';
            temp.department[sizeof(temp.department) - 1] = '\0';
            *user = temp; // Trả về thông tin người dùng
            fclose(f);
            SDcard_Unlock();
            return ESP_OK;
        }
    }
    fclose(f);
    SDcard_Unlock();
    return ESP_ERR_NOT_FOUND;
}

esp_err_t Sheet_Delete(User_Sheet_Object_t *user)
{
    SDCard_Lock();
    FILE *f_src = fopen(USER_SHEET_PATH, "rb");
    FILE *f_dst = fopen(TEMP_USER_SHEET_PATH, "wb");
    if (!f_src || !f_dst)
    {
        if (f_src)
            fclose(f_src);
        if (f_dst)
            fclose(f_dst);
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
            // Xóa file backup vân tay
            char fp_path[64];
            if (temp.finger_uid != 0xFFFF) {
                snprintf(fp_path, sizeof(fp_path), "/sdcard/sheets/fp/%d.bin", temp.finger_uid);
                unlink(fp_path);
            }
            if (temp.finger_uid_2 != 0xFFFF) {
                snprintf(fp_path, sizeof(fp_path), "/sdcard/sheets/fp/%d.bin", temp.finger_uid_2);
                unlink(fp_path);
            }
            continue;
        }
        fwrite(&temp, USER_SIZE, 1, f_dst);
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

esp_err_t Sheet_Update(User_Sheet_Object_t *user)
{
    SDCard_Lock();
    FILE *f = fopen(USER_SHEET_PATH, "r+b");
    if (!f)
    {
        // Neu chua co file, goi Sheet_Enroll de tao moi
        SDcard_Unlock();
        return Sheet_Enroll(user);
    }
    User_Sheet_Object_t temp;
    bool found = false;

    while (fread(&temp, USER_SIZE, 1, f) == 1)
    {
        if (strncmp(temp.user_id, user->user_id, sizeof(temp.user_id)) == 0)
        {
            found = true;
            // Quay lui dung 1 ban ghi de ghi de truc tiep (In-place update), chi ton ~5ms
            fseek(f, -(long)USER_SIZE, SEEK_CUR);
            fwrite(user, USER_SIZE, 1, f);
            fflush(f);
            break;
        }
    }
    fclose(f);
    SDcard_Unlock();

    if (!found)
    {
        return Sheet_Enroll(user);
    }
    return ESP_OK;
}

esp_err_t Sheet_LogCSV_Dynamic(const char *file_name, const char *time_str, const User_Sheet_Object_t *user)
{
    char full_path[64];
    snprintf(full_path, sizeof(full_path), "%s/%s", DIR_LOGS, file_name);

    SDCard_Lock();
    FILE *f = fopen(full_path, "a");
    if (f == NULL)
    {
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

esp_err_t Sheet_LogUnsynced(const log_msg_t *log_entry)
{
    SDCard_Lock();
    FILE *f = fopen(UNSYNC_LOG_PATH, "ab");
    if (f)
    {
        fwrite(log_entry, sizeof(log_msg_t), 1, f);
        fclose(f);
    }
    SDcard_Unlock();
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
        SDcard_Unlock();
        snprintf(json_buf, max_len, "[]");
        return ESP_FAIL;
    }
    size_t offset = snprintf(json_buf, max_len, "[");
    bool is_first = true;
    struct dirent *entry;

    while ((entry = readdir(dir)) != NULL)
    {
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
                break;
            }
        }
    }
    closedir(dir);
    SDcard_Unlock();
    snprintf(json_buf + offset, max_len - offset, "]");
    return ESP_OK;
}

esp_err_t Sheet_List_GetChunk(uint32_t start_index, uint16_t request_count, User_Sheet_Object_t *out_users, uint16_t *out_actual_count)
{
    *out_actual_count = 0;
    SDCard_Lock();
    FILE *f = fopen(USER_SHEET_PATH, "rb");
    if (!f)
    {
        SDcard_Unlock();
        return ESP_FAIL;
    }
    if (fseek(f, start_index * USER_SIZE, SEEK_SET) == 0)
    {
        *out_actual_count = fread(out_users, USER_SIZE, request_count, f);
    }
    fclose(f);
    SDcard_Unlock();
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

    httpd_resp_set_type(req, "text/csv");
    char disposition[64];
    snprintf(disposition, sizeof(disposition), "attachment; filename=\"%s\"", filename);
    httpd_resp_set_hdr(req, "Content-Disposition", disposition);

    char chunk[1024];
    size_t chunk_size;
    while ((chunk_size = fread(chunk, 1, sizeof(chunk), f)) > 0)
    {
        if (httpd_resp_send_chunk(req, chunk, chunk_size) != ESP_OK)
            break;
    }
    fclose(f);
    SDcard_Unlock();
    httpd_resp_send_chunk(req, NULL, 0);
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

    if (start_pos == 0)
        fgets(line, sizeof(line), f); // Bỏ qua Header nếu đọc từ đầu

    while (fgets(line, sizeof(line), f))
    {
        line[strcspn(line, "\r\n")] = 0;
        char *saveptr; // Dùng cho strtok_r an toàn

        // SỬA LỖI: Dùng strtok_r thay cho strtok để chống lỗi đa luồng (Thread-safe)
        char *time = strtok_r(line, ",", &saveptr);
        char *id = strtok_r(NULL, ",", &saveptr);
        char *name = strtok_r(NULL, ",", &saveptr);
        char *dept = strtok_r(NULL, ",", &saveptr);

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
    SDCard_Lock();
    if (unlink(USER_SHEET_PATH) == 0)
    {
        ESP_LOGI(TAG, "Đã xóa toàn bộ database thành công!");
        
        // Xóa luôn toàn bộ file trong thư mục fp
        DIR *dir = opendir("/sdcard/sheets/fp");
        if (dir) {
            struct dirent *ent;
            while ((ent = readdir(dir)) != NULL) {
                if (strstr(ent->d_name, ".bin") != NULL) {
                    char file_path[300];
                    snprintf(file_path, sizeof(file_path), "/sdcard/sheets/fp/%s", ent->d_name);
                    unlink(file_path);
                    vTaskDelay(pdMS_TO_TICKS(5)); // Tránh WDT khi xóa quá nhiều file
                }
            }
            closedir(dir);
        }

        SDcard_Unlock();
        return ESP_OK;
    }
    else
    {
        if (errno == ENOENT)
        {
            SDcard_Unlock();
            return ESP_OK;
        }
        ESP_LOGE(TAG, "Lỗi xóa database! Errno: %d", errno);
        SDcard_Unlock();
        return ESP_FAIL;
    }
}

esp_err_t Sheet_DeleteLogFile(const char* filename)
{
    if (filename == NULL || strstr(filename, "..") != NULL || strchr(filename, '/') != NULL || strchr(filename, '\\') != NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }

    char full_path[64];
    snprintf(full_path, sizeof(full_path), "%s/%s", DIR_LOGS, filename);

    SDCard_Lock();
    if (unlink(full_path) == 0)
    {
        ESP_LOGI(TAG, "Đã xóa log file: %s", full_path);
        SDcard_Unlock();
        return ESP_OK;
    }
    else
    {
        ESP_LOGE(TAG, "Lỗi xóa log file %s! Errno: %d", full_path, errno);
        SDcard_Unlock();
        return ESP_FAIL;
    }
}