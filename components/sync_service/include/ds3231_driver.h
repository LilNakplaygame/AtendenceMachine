#ifndef DS3231_DRIVER_H
#define DS3231_DRIVER_H

#include <time.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C"
{
#endif

    // Kiểm tra xem DS3231 có đang cắm trên bus I2C không
    esp_err_t ds3231_check_connection(void);

    // Lấy giờ từ DS3231
    esp_err_t ds3231_get_time(struct tm *timeinfo);

    // Cài đặt giờ cho DS3231
    esp_err_t ds3231_set_time(struct tm *timeinfo);

#ifdef __cplusplus
}
#endif

#endif // DS3231_DRIVER_H