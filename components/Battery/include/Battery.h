#ifndef BATTERY_H
#define BATTERY_H

#include <stdbool.h> // Bổ sung thư viện cho kiểu bool
#include "esp_err.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_adc/adc_cali.h"

#ifdef __cplusplus
extern "C" {
#endif

// Struct quản lý trạng thái và Handle của ADC (Không cần bận tâm bên trong có gì)
typedef struct
{
    adc_oneshot_unit_handle_t adc_handle;
    adc_cali_handle_t cali_handle;
    adc_channel_t channel;
    bool has_cali;
} adc_voltage_dev_t;

/**
 * @brief Hàm 1: Khởi tạo phần cứng ADC và bộ hiệu chuẩn (Chỉ gọi 1 lần lúc cấu hình)
 * @param dev      Con trỏ trỏ tới struct quản lý cấu hình
 * @param unit     Bộ ADC (ADC_UNIT_1 hoặc ADC_UNIT_2)
 * @param channel  Kênh ADC cần đo (VD: ADC_CHANNEL_0)
 * @param atten    Mức suy giảm tín hiệu (VD: ADC_ATTEN_DB_12 cho dải đo 3.1V)
 * @return esp_err_t ESP_OK nếu thành công
 */
esp_err_t adc_voltage_init(adc_voltage_dev_t *dev, adc_unit_t unit, adc_channel_t channel, adc_atten_t atten);

/**
 * @brief Hàm 2: Đọc điện áp thực tế (mV) từ chân ADC đã cấu hình (Gọi liên tục trong loop)
 * @param dev      Con trỏ trỏ tới struct đã được khởi tạo trước đó
 * @return int     Điện áp (mV), trả về -1 nếu có lỗi đọc
 */
int adc_voltage_read_mv(adc_voltage_dev_t *dev);

/**
 * @brief Hàm phụ: Giải phóng tài nguyên phần cứng (Nếu không dùng tới ADC này nữa)
 * @param dev      Con trỏ trỏ tới struct đã được khởi tạo
 */
void adc_voltage_deinit(adc_voltage_dev_t *dev);

#ifdef __cplusplus
}
#endif

#endif // BATTERY_H