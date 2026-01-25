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

esp_err_t Sheet_ClearAll()
{
    unlink(STUDENT_SHEET_PATH);
    unlink(TEMP_STUDENT_SHEET_PATH);
    unlink(NEW_ACTION_SHEET_PATH);
    unlink(LOG_SHEET_PATH);
    return ESP_OK;
}

esp_err_t Sheet_Enroll(Student_Sheet_Object_t *student)
{
    FILE *f = fopen(STUDENT_SHEET_PATH, "ab");
    if (!f)
        return ESP_FAIL;
    fwrite(student, STU_SIZE, 1, f);
    fclose(f);

    FILE *f_act = fopen(NEW_ACTION_SHEET_PATH, "ab");
    if (!f_act)
        return ESP_FAIL;

    Action_Log_Object_t act;
    act.action_type = ENROLL_ACTION;
    act.student_data = *student;
    fwrite(&act, ACT_SIZE, 1, f_act);
    struct tm bd;
    localtime_r(&student->birthday, &bd);
    ESP_LOGI(TAG, "Enroll success: ");
    printf("%.*s, %.*s, %.*s, %u, %.*s, %02d/%02d/%04d, %s\n",
           sizeof(student->student_id), student->student_id,
           sizeof(student->name), student->name,
           sizeof(student->clazz), student->clazz,
           student->finger_uid, sizeof(student->card_uid), student->card_uid,
           bd.tm_mday, bd.tm_mon + 1, bd.tm_year + 1900, student->ismale ? "Nam" : "Nu");
    fclose(f_act);

    return ESP_OK;
}

esp_err_t Sheet_Search(Student_Sheet_Object_t *student, bool *result)
{
    *result = false;
    FILE *f = fopen(STUDENT_SHEET_PATH, "rb");
    if (!f)
        return ESP_ERR_NOT_FOUND;

    Student_Sheet_Object_t temp;

    bool check_finger = (student->finger_uid > 0);
    bool check_card = (student->card_uid[0] != '\0');

    while (fread(&temp, STU_SIZE, 1, f) == 1)
    {
        bool is_match = false;

        if (check_finger && (temp.finger_uid == student->finger_uid))
        {
            is_match = true;
        }

        if (!is_match && check_card)
        {
            if (strncmp(temp.card_uid, student->card_uid, sizeof(temp.card_uid)) == 0)
            {
                is_match = true;
            }
        }

        if (is_match)
        {
            *result = true;
            *student = temp;
            break;
        }
    }

    fclose(f);
    return ESP_OK;
}

esp_err_t Sheet_Delete(Student_Sheet_Object_t *student)
{
    FILE *f_src = fopen(STUDENT_SHEET_PATH, "rb");
    if (!f_src)
        return ESP_FAIL;

    FILE *f_dst = fopen(TEMP_STUDENT_SHEET_PATH, "wb");
    if (!f_dst)
    {
        fclose(f_src);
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
        if (rename(TEMP_STUDENT_SHEET_PATH, STUDENT_SHEET_PATH) != 0)
        {
            ESP_LOGE(TAG, "Rename failed");
            return ESP_FAIL;
        }
    }
    else
    {
        unlink(TEMP_STUDENT_SHEET_PATH);
    }

    return ESP_OK;
}

esp_err_t Sheet_Update(Student_Sheet_Object_t *student)
{
    FILE *f_src = fopen(STUDENT_SHEET_PATH, "rb");
    if (!f_src)
        return ESP_FAIL;

    FILE *f_dst = fopen(TEMP_STUDENT_SHEET_PATH, "wb");
    if (!f_dst)
    {
        fclose(f_src);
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
            struct tm bd;
            localtime_r(&student->birthday, &bd);
            ESP_LOGI(TAG, "Update success: ");
            printf("%.*s, %.*s, %.*s, %u, %.*s, %02d/%02d/%04d, %s\n",
                   sizeof(student->student_id), student->student_id,
                   sizeof(student->name), student->name,
                   sizeof(student->clazz), student->clazz,
                   student->finger_uid, sizeof(student->card_uid), student->card_uid,
                   bd.tm_mday, bd.tm_mon + 1, bd.tm_year + 1900, student->ismale ? "Nam" : "Nu");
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

    return ESP_OK;
}

esp_err_t Sheet_LogCheckIn(Log_Sheet_Object_t *log_entry)
{
    FILE *f = fopen(LOG_SHEET_PATH, "ab");
    if (!f)
        return ESP_FAIL;

    fwrite(log_entry, sizeof(Log_Sheet_Object_t), 1, f);
    fclose(f);
    return ESP_OK;
}

esp_err_t Sheet_PostNewAction(bool (*post)(char *))
{
    FILE *f = fopen(NEW_ACTION_SHEET_PATH, "rb");
    if (f == NULL)
    {
        return ESP_FAIL;
    }

    char post_data[256];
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

    char post_data[256];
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
    if (f_iterator != NULL)
        fclose(f_iterator);

    f_iterator = fopen(STUDENT_SHEET_PATH, "rb");
    if (f_iterator == NULL)
    {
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
}