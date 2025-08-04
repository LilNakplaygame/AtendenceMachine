#ifndef _AS608_H
#define _AS608_H

#include "driver/uart.h"
#include "esp_err.h"
#include "esp_log.h"
#include "esp_timer.h"
#include <stdint.h>
#include <string.h>

esp_err_t as608_get_image(void);
esp_err_t as608_image2Tz(uint8_t buffer_id);
esp_err_t as608_regModel(void);
esp_err_t as608_store(uint16_t page_id);
esp_err_t as608_search(uint16_t* finger_id, uint16_t* match_score);
esp_err_t as608_deletChar(uint16_t page_id);
esp_err_t as608_empty(void);

#endif