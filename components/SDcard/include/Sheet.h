#pragma once
#include <stdint.h>
#include <time.h>
#include <esp_err.h>

#define DELETE_ACTION -1
#define UPDATE_ACTION 0
#define ENROLL_ACTION 1

typedef struct
{
    char student_id[12];
    char name[64];
    char clazz[16];
    uint16_t finger_uid;
    char card_uid[24];
} Student_Sheet_Object_t;

typedef struct Sheet
{
    time_t timestamp;
    char student_id[12];
    char name[64];
    char clazz[16];
    uint16_t finger_uid;
    char card_uid[24];

} Log_Sheet_Object_t;

esp_err_t Sheet_CreateSheet();

esp_err_t Sheet_Enroll(Student_Sheet_Object_t *student);

esp_err_t Sheet_Delete(Student_Sheet_Object_t *student);

esp_err_t Sheet_Search(Student_Sheet_Object_t *student, bool *result);

esp_err_t Sheet_Update(Student_Sheet_Object_t *student);

esp_err_t Sheet_LogCheckIn(Log_Sheet_Object_t *student);