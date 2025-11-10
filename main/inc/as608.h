#ifndef AS608_H
#define AS608_H

#include <stdint.h>
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/event_groups.h"
#include "driver/gpio.h"

#define AS608_UART_NUM UART_NUM_2
#define AS608_ADDR 0xFFFFFFFF
#define AS608_BAUD_SETTTING 115200
#define AS608_DATA_PACKET_SIZE 0
#define AS608_SEC_LEVEL 5
#define AS608_ENROLL_ID 1
#define AS608_MAX_FINGER 20
#define AS608_MAX_SEARCH 100

// UART configuration for AS608
#define AS608_UART_TX_PIN 17
#define AS608_UART_RX_PIN 16
#define AS608_UART_BAUDRATE 115200
#define AS608_UART_BUF_SIZE 1024
#define AS608_IRQ_PIN 27

// AS608 event bits
#define BIT_AS608_FINGER_DETECTED (1 << 0)

#define AS608_SEARCH_TIMEOUT_MS 4000

#define AS608_ENROLL_TIMEOUT_MS 15000
#define AS608_ENROLL_FINGER_TIMEOUT_MS 7000 // 7 giây cho mỗi lần đặt ngón tay
#define AS608_ENROLL_MAX_RETRIES 3

typedef struct
{
    uint16_t id;
    uint16_t score;
} finger_data_t;

esp_err_t as608_session_begin(TickType_t timeout_ticks);
void as608_session_end(void);
void as608_register_notify_task(TaskHandle_t t);
bool as608_wait_irq(uint32_t timeout_ms);

esp_err_t as608_init(void);
esp_err_t as608_do_enroll(uint16_t *id_out);
esp_err_t as608_do_search(finger_data_t *out);
esp_err_t as608_do_empty(void);
esp_err_t as608_delete_fingerprint(uint16_t finger_id);
esp_err_t as608_find_empty_slot(uint16_t *finger_id);

#endif