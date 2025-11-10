
#ifndef APP_LOGIC_H
#define APP_LOGIC_H

#include "esp_err.h"
#include <stdint.h>
#include <stdbool.h>

typedef struct
{
    char name[64];
    char student_id[32];
    char class_name[32];
} enroll_request_t;

typedef struct
{
    char mssv[32];       // student id
    char name[64];       // full name
    char class_name[32]; // class
} member_update_request_t;

typedef enum
{
    ENROLL_STATUS_SUCCESS = 0,   // Thành công
    ENROLL_STATUS_FINGER_FAILED, // Lỗi quét vân tay
    ENROLL_STATUS_CARD_TIMEOUT,  // Timeout quét thẻ
    ENROLL_STATUS_SEND_FAILED,   // Gửi GAS thất bại
    ENROLL_STATUS_INVALID_INPUT  // Input không hợp lệ
} enroll_status_t;

typedef struct
{
    enroll_status_t status;
    uint16_t finger_id;
    char card_uid[20];
} enroll_result_t;

esp_err_t app_logic_init(void);
esp_err_t app_members_list_json(char *out_json, size_t max_len);
esp_err_t app_enroll_member(const enroll_request_t *request, enroll_result_t *result);
esp_err_t app_delete_member(const char *mssv, int finger_id);
esp_err_t app_update_member(const member_update_request_t *req);

#endif