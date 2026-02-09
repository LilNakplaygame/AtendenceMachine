#pragma once
#include <stdint.h>
#include <time.h>
#include <stdbool.h>
#include "esp_err.h"
#include "SDcard.h"

#define DELETE_ACTION -1
#define UPDATE_ACTION 0
#define ENROLL_ACTION 1

typedef struct __attribute__((packed))
{
    char student_id[8];
    char name[64];
    char clazz[16];
    uint16_t finger_uid;
    char card_uid[10];
    int64_t birthday;
    bool ismale;
} Student_Sheet_Object_t;

typedef struct __attribute__((packed))
{
    int64_t timestamp;
    Student_Sheet_Object_t student_data;
} Log_Sheet_Object_t;

typedef struct __attribute__((packed))
{
    int8_t action_type;
    Student_Sheet_Object_t student_data;
} Action_Log_Object_t;

extern const size_t STU_SIZE;
extern const size_t LOG_SIZE;
extern const size_t ACT_SIZE;

void Sheet_Init_Mutex(void);

esp_err_t Sheet_ClearStuDB();

esp_err_t Sheet_ClearLogs(void);

esp_err_t Sheet_FactoryReset(void);
/**
 * @brief Ghi một record vào file tạm (transactional update).
 * @param[in] temp_path Đường dẫn file tạm
 * @param[in] student Pointer đến student object
 * @return ESP_OK nếu thành công, ESP_FAIL nếu lỗi.
 */

esp_err_t Sheet_PrepareUpdate(void);

esp_err_t Sheet_WriteTempRecord(Student_Sheet_Object_t *student);

/**
 * @brief Commit transactional update (atomic swap temp → main).
 * @param[in] temp_path Đường dẫn file tạm
 * @return ESP_OK nếu thành công, ESP_FAIL nếu lỗi.
 */
esp_err_t Sheet_CommitUpdate(void);
void Sheet_CancelUpdate(void);
/**
 * @brief Đăng kí học sinh mới.
 * @param[in] student địa chỉ đến tối tượng cần thêm.
 * @return
 * - ESP_OK nếu thành công.
 * - ESP_FAIL nếu mở file không được.
 */
esp_err_t Sheet_Enroll(Student_Sheet_Object_t *student);

/**
 * @brief Xóa học sinh.
 * @param[in] student địa chỉ đến tối tượng cần xóa.
 * @return
 * - ESP_OK nếu thành công.
 * - ESP_FAIL nếu mở file không được.
 */
esp_err_t Sheet_Delete(Student_Sheet_Object_t *student);

/**
 * @brief Tìm kiếm học sinh trong danh sách đã đăng kí
 * @param[in, out] student địa chỉ con trỏ học sinh cần tìm (vân tay hoặc thẻ), trả ra thông tin của học sinh đó nếu tìm thấy
 * @param[out] result true nếu tìm được, false nếu không tìm thấy.
 * @return ESP_OK nếu thực hiện thành công.
 */
esp_err_t Sheet_Search(Student_Sheet_Object_t *student, bool *result);

/**
 * @brief Cập nhập lại thông tin học sinh.
 * Tìm theo mã số sinh viên và sửa thông tin theo thông tin mới.
 * @param[in] student Thông tin sửa thành.
 * @return ESP_OK nếu thực hiện thành công.
 */

esp_err_t Sheet_Update(Student_Sheet_Object_t *student);

/**
 * @brief Thêm thông tin check-in.
 * @param[in] log Thông tin của người check-in.
 * @return ESP_OK nếu thực hiện thành công.
 */
esp_err_t Sheet_LogCheckIn(Log_Sheet_Object_t *log);

/**
 * @brief Đọc thông tin chỉnh sửa chưa được ập nhập và cập nhập lên google sheet. Sau đó reset.
 * @param[in] post Hàm thực hiện HTTP POST
 * @return ESP_OK nếu thực hiện thành công.
 */
esp_err_t Sheet_PostNewAction(bool (*post)(char *));

/**
 * @brief Đọc thông tin các log chưa được cập nhập lên google sheet rồi post. Sau đó reset
 * @param[in] post Hàm thực hiện HTTP POST
 * @return ESP_OK nếu thực hiện thành công
 */
esp_err_t Sheet_PostNewLog_Batch(bool (*post_batch)(const char *csv, size_t len));

esp_err_t Sheet_List_Begin(void);

esp_err_t Sheet_List_Next(Student_Sheet_Object_t *out_student);

void Sheet_List_End(void);
