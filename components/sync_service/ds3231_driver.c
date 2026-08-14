#include "ds3231_driver.h"
#include "driver/i2c_master.h" // Sử dụng thư viện MỚI giống hệt PN532
#include "esp_log.h"

static const char *TAG = "DS3231";

#define DS3231_ADDR 0x68
#define I2C_PORT_NUM 0 // Trùng với cổng của PN532 (I2C_NUM_0)

// Biến lưu trữ thiết bị DS3231 trên đường truyền I2C
static i2c_master_dev_handle_t ds3231_dev_handle = NULL;

// Hàm phụ trợ chuyển đổi Thập phân <-> BCD
static uint8_t bcd2dec(uint8_t val) { return ((val / 16 * 10) + (val % 16)); }
static uint8_t dec2bcd(uint8_t val) { return ((val / 10 * 16) + (val % 10)); }

// Hàm nội bộ: Đăng ký DS3231 vào "ké" đường I2C của PN532
static esp_err_t ds3231_init_device(void)
{
    if (ds3231_dev_handle != NULL) return ESP_OK; // Đã init rồi thì thôi

    i2c_master_bus_handle_t bus_handle;
    // Lấy lại cái Bus mà PN532 đã tạo ra trước đó
    esp_err_t err = i2c_master_get_bus_handle(I2C_PORT_NUM, &bus_handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Không lấy được I2C Bus (Có thể PN532 chưa khởi tạo)!");
        return err;
    }

    // Cấu hình thông số cho DS3231
    i2c_device_config_t dev_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = DS3231_ADDR,
        .scl_speed_hz = 100000,
    };

    // Gắn DS3231 vào Bus chung
    err = i2c_master_bus_add_device(bus_handle, &dev_cfg, &ds3231_dev_handle);
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "Đã gắn thành công DS3231 vào I2C Bus chung với PN532!");
    }
    return err;
}

esp_err_t ds3231_check_connection(void)
{
    if (ds3231_init_device() != ESP_OK) return ESP_FAIL;

    // Đọc thử 1 byte ở thanh ghi 0x00 xem chip có trả lời không
    uint8_t reg = 0x00;
    uint8_t data;
    return i2c_master_transmit_receive(ds3231_dev_handle, &reg, 1, &data, 1, 100);
}

esp_err_t ds3231_get_time(struct tm *timeinfo)
{
    if (ds3231_init_device() != ESP_OK) return ESP_FAIL;

    uint8_t reg_addr = 0x00;
    uint8_t data[7];

    // Giao thức mới: Gửi địa chỉ 0x00 rồi đọc liên tiếp 7 bytes (1 dòng code thay vì 8 dòng như xưa)
    esp_err_t ret = i2c_master_transmit_receive(ds3231_dev_handle, &reg_addr, 1, data, 7, 100);

    if (ret == ESP_OK)
    {
        timeinfo->tm_sec = bcd2dec(data[0] & 0x7F);
        timeinfo->tm_min = bcd2dec(data[1]);
        timeinfo->tm_hour = bcd2dec(data[2] & 0x3F);
        timeinfo->tm_mday = bcd2dec(data[4]);
        timeinfo->tm_mon = bcd2dec(data[5] & 0x1F) - 1;
        timeinfo->tm_year = bcd2dec(data[6]) + 100;
    }
    return ret;
}

esp_err_t ds3231_set_time(struct tm *timeinfo)
{
    if (ds3231_init_device() != ESP_OK) return ESP_FAIL;

    uint8_t data[8];
    data[0] = 0x00; // Địa chỉ thanh ghi bắt đầu ghi
    data[1] = dec2bcd(timeinfo->tm_sec);
    data[2] = dec2bcd(timeinfo->tm_min);
    data[3] = dec2bcd(timeinfo->tm_hour);
    data[4] = 1; // Thứ trong tuần
    data[5] = dec2bcd(timeinfo->tm_mday);
    data[6] = dec2bcd(timeinfo->tm_mon + 1);
    data[7] = dec2bcd(timeinfo->tm_year - 100);

    // Bắn 8 bytes vào chip
    return i2c_master_transmit(ds3231_dev_handle, data, 8, 100);
}