#include <stdio.h>
#include "esp_check.h"
#include "Sheet.h"
#include "SDcard.h"

static const char *STUDENT_SHEET_PATH = "/sdcard/sheets/stu.csv";
static const char *TEMP_STUDENT_SHEET_PATH = "/sdcard/sheets/stu_t.csv";

static const char *NEW_ACTION_SHEET_PATH = "/sdcard/sheets/new.csv";

static const char *LOG_SHEET_PATH = "/sdcard/sheets/log.csv";
static const char *TEMP_LOG_SHEET_PATH = "/sdcard/sheets/log_t.csv";

static const char *TAG = "SHEET";

esp_err_t Sheet_CreateSheet()
{
    FILE *student_file = fopen(STUDENT_SHEET_PATH, "w");
    FILE *log_file = fopen(LOG_SHEET_PATH, "w");
    FILE *newact_file = fopen(NEW_ACTION_SHEET_PATH, "w");
    if (!student_file || !log_file)
    {
        fclose(student_file);
        fclose(log_file);
        fclose(newact_file);
        return ESP_FAIL;
    }
    fprintf(student_file, "%s,%s,%s,%s,%s\n", "student_id", "name", "clazz", "finger_uid", "card_uid");
    fprintf(log_file, "%s,%s,%s,%s,%s,%s\n", "timestamp", "student_id", "name", "clazz", "finger_uid", "card_uid");
    fprintf(newact_file, "%s,%s,%s,%s,%s,%s\n", "action", "student_id", "name", "clazz", "finger_uid", "card_uid");
    fclose(student_file);
    fclose(log_file);
    fclose(newact_file);
    return ESP_OK;
}

esp_err_t Sheet_Enroll(Student_Sheet_Object_t *student)
{
    FILE *file = fopen(STUDENT_SHEET_PATH, "a");
    FILE *new_act_file = fopen(NEW_ACTION_SHEET_PATH, "a");
    if (!file || !new_act_file)
    {
        fclose(file);
        fclose(new_act_file);
        return ESP_FAIL;
    }

    fprintf(file, "%s,%s,%s,%hu,%s\n",
            student->student_id, student->name, student->clazz,
            student->finger_uid, student->card_uid);
    fprintf(new_act_file, "%d,%s,%s,%s,%hu,%s\n",
            ENROLL_ACTION, student->student_id, student->name,
            student->clazz, student->finger_uid, student->card_uid);
    fclose(file);
    fclose(new_act_file);
    return ESP_OK;
}

esp_err_t Sheet_Delete(Student_Sheet_Object_t *student)
{
    FILE *file = fopen(STUDENT_SHEET_PATH, "r");
    FILE *temp_file = fopen(TEMP_STUDENT_SHEET_PATH, "w");
    FILE *new_act_file = fopen(NEW_ACTION_SHEET_PATH, "a");
    if (!file || !temp_file || !new_act_file)
    {
        fclose(file);
        fclose(temp_file);
        fclose(new_act_file);
        return ESP_FAIL;
    }

    char line[128];
    char line_copy[128];
    while (fgets(line, sizeof(line), file))
    {
        strcpy(line_copy, line);
        Student_Sheet_Object_t object_temp;
        int item = sscanf(line_copy, "%[^,], %[^,], %[^,], %hu, %s", object_temp.student_id, object_temp.name,
                          object_temp.clazz, &object_temp.finger_uid, object_temp.card_uid);
        if (item == 5 && strcmp(object_temp.student_id, student->student_id) == 0)
        {
            fprintf(new_act_file, "%d,%s,%s,%s,%u,%s\n",
                    DELETE_ACTION, object_temp.student_id, object_temp.name,
                    object_temp.clazz, object_temp.finger_uid, object_temp.card_uid);
            continue; // Nếu đúng là id đang tìm thì không lưu qua file mới
        }
        else
        {
            fputs(line, temp_file);
        }
    }
    fclose(file);
    fclose(temp_file);
    fclose(new_act_file);
    esp_err_t err = ESP_OK;
    err = SDcard_Delete(STUDENT_SHEET_PATH);
    if (err != ESP_OK)
        return err;
    if (rename(TEMP_STUDENT_SHEET_PATH, STUDENT_SHEET_PATH) == -1)
    {
        ESP_LOGE(TAG, "rename failed, retry");
        rename(TEMP_STUDENT_SHEET_PATH, STUDENT_SHEET_PATH);
        return ESP_FAIL;
    }
    return err;
}

esp_err_t Sheet_Update(Student_Sheet_Object_t *student)
{
    FILE *file = fopen(STUDENT_SHEET_PATH, "r");
    FILE *temp_file = fopen(TEMP_STUDENT_SHEET_PATH, "w");
    FILE *new_act_file = fopen(NEW_ACTION_SHEET_PATH, "a");
    if (!file || !temp_file || !new_act_file)
    {
        fclose(file);
        fclose(temp_file);
        fclose(new_act_file);
        return ESP_FAIL;
    }

    char line[128];
    char line_copy[128];
    while (fgets(line, sizeof(line), file))
    {
        strcpy(line_copy, line);
        Student_Sheet_Object_t object_temp;
        printf("%s\n", student->clazz);
        int item = sscanf(line_copy, "%[^,], %[^,], %[^,], %hu, %s", object_temp.student_id, object_temp.name,
                          object_temp.clazz, &object_temp.finger_uid, object_temp.card_uid);
        if (item == 5 && strcmp(object_temp.student_id, student->student_id) == 0)
        {
            fprintf(new_act_file, "%d,%s,%s,%s,%u,%s\n",
                    UPDATE_ACTION, student->student_id, student->name,
                    student->clazz, student->finger_uid, student->card_uid);
            fprintf(temp_file, "%s, %s, %s, %u, %s\n",
                    student->student_id, student->name, student->clazz,
                    student->finger_uid, student->card_uid);
        }
        else
        {
            fputs(line, temp_file);
        }
    }
    fclose(file);
    fclose(temp_file);
    fclose(new_act_file);
    esp_err_t err = ESP_OK;
    err = SDcard_Delete(STUDENT_SHEET_PATH);
    if (err != ESP_OK)
        return err;
    if (rename(TEMP_STUDENT_SHEET_PATH, STUDENT_SHEET_PATH) == -1)
    {
        ESP_LOGE(TAG, "rename failed, retry");
        rename(TEMP_STUDENT_SHEET_PATH, STUDENT_SHEET_PATH);
        return ESP_FAIL;
    }
    return err;
}

esp_err_t Sheet_Search(Student_Sheet_Object_t *student, bool *result)
{
    *result = false;
    FILE *f = fopen(STUDENT_SHEET_PATH, "r");
    if (!f)
    {
        fclose(f);
        return ESP_FAIL;
    }

    char line[128];
    while (fgets(line, sizeof(line), f))
    {
        Student_Sheet_Object_t object_temp;
        int item = sscanf(line, "%[^,], %[^,], %[^,], %hu, %s", object_temp.student_id, object_temp.name,
                          object_temp.clazz, &object_temp.finger_uid, object_temp.card_uid);
        if (item == 5 && strcmp(object_temp.student_id, student->student_id) == 0)
        {
            *result = true;
            fclose(f);
            return ESP_OK;
        }
    }
    fclose(f);
    return ESP_FAIL;
}

esp_err_t Sheet_LogCheckIn(Log_Sheet_Object_t *student)
{
    FILE *log_file = fopen(LOG_SHEET_PATH, "w");
    if (!log_file)
    {
        ESP_LOGE(TAG, "log failed!");
        return ESP_FAIL;
    }
    fprintf(log_file, "%lld,%s,%s,%s,%u,%s", student->timestamp, student->student_id,
            student->name, student->clazz, student->finger_uid, student->card_uid);
    return ESP_OK;
}

esp_err_t Sheet_LogReset()
{
    SDcard_Delete(LOG_SHEET_PATH);
    FILE *log_file = fopen(LOG_SHEET_PATH, "w");
    if (!log_file)
    {
        return ESP_FAIL;
    }
    fprintf(log_file, "%s,%s,%s,%s,%s,%s\n", "timestamp", "student_id", "name", "clazz", "finger_uid", "card_uid");
    fclose(log_file);
    return ESP_OK;
}