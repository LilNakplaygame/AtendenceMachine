#ifndef APP_DEF_H
#define APP_DEF_H

#include <stdint.h> // Bắt buộc phải có thư viện này để dùng kiểu uint16_t
#include <stdbool.h>
// ==========================================
// 1. CẤU HÌNH PHẦN CỨNG (HARDWARE PINS & CONFIGS)
// ==========================================
#define BUTTON_GPIO_NUM 4
#define BUTTON_ACTIVE_LEVEL 0
#define BUTTON_DEBOUNCE_MS 50
#define BUTTON_LONG_PRESS_MS 2000

#define AS608_TX_GPIO_NUM 43
#define AS608_RX_GPIO_NUM 44
#define AS608_IRQ_GPIO_NUM 21
#define AS608_BAUDRATE 115200

#define PN532_SDA_GPIO_NUM 7
#define PN532_SCL_GPIO_NUM 15
#define PN532_RST_GPIO_NUM 5
#define PN532_IRQ_GPIO_NUM 6

// ==========================================
// 2. CÁC CẤU TRÚC DỮ LIỆU DÙNG CHUNG (CORE DATA STRUCTURES)
// ==========================================

// Phân loại nguồn quẹt điểm danh
typedef enum
{
    RFID,
    FINGER
} attendance_type;

// Gói dữ liệu điểm danh gửi từ Cảm biến -> Bộ xử lý trung tâm
typedef struct
{
    attendance_type type; // Loại điểm danh (Thẻ hay Vân tay)
    char card_uid[21];    // Mã thẻ từ (nếu có)
    uint16_t finger_id;   // Mã ID vân tay (nếu có)
    uint64_t scan_uptime_us;
} attendance_event_t;

typedef struct __attribute__((packed))
{
    int64_t birthday;      // 8 bytes
    uint16_t finger_uid;   // 2 bytes (Ngón chính)
    uint16_t finger_uid_2; // 2 bytes (Ngón phụ) <--- ĐÃ THÊM
    bool is_male;          // 1 byte

    char user_id[16];    // 16 bytes
    char card_uid[16];   // 16 bytes (Chuẩn cho Mifare 1K)
    char department[32]; // 32 bytes (Tăng lên để ghi có dấu tiếng Việt không bị Crash)
    char name[64];       // 64 bytes
    bool is_active;      // 1 byte
} User_Sheet_Object_t;

typedef struct
{
    bool is_cmd_sync_offline;
    User_Sheet_Object_t user_data;
    char time_str[32];
    uint64_t scan_uptime_us;
    bool is_time_synced;
} log_msg_t;

#endif // APP_DEF_H