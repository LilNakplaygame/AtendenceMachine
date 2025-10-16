#ifndef AS608_H
#define AS608_H

#include <stdint.h>
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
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

// AS608 interrupt pin
#define AS608_IRQ_PIN GPIO_NUM_27

typedef struct
{
    uint16_t id;
    uint16_t score;
} finger_data_t;

// Singleton-style init using predefined macros (AS608_SEC_LEVEL, AS608_ADDR, AS608_DATA_PACKET_SIZE, AS608_BAUD_SETTTING)
void as608_init(void); // Updated to reflect new signature without parameters
esp_err_t as608_do_enroll(uint16_t *id_out);
esp_err_t as608_do_search(finger_data_t *out);
esp_err_t as608_do_empty(void);
esp_err_t as608_delete_finger(uint16_t finger_id);

#endif