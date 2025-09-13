#ifndef GPIO_H
#define GPIO_H

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "driver/gpio.h"

#define AS608_IRQ_Pin GPIO_NUM_27
#define ENROLL_PIN GPIO_NUM_19
#define EMPTY_PIN GPIO_NUM_21

#define BIT_IRQ (1 << 0)
#define BIT_ENROLL (1 << 1) // Dùng cho web server, không phải GPIO
#define BIT_EMPTY (1 << 2)
#define BIT_WIFI_WAKE_SYNC (1 << 4) // GPIO ENROLL button trigger này

typedef enum
{
    EVT_ENROLL,
    EVT_EMPTY,
    EVT_AS608
} event_type_t;

typedef struct
{
    event_type_t type;
    uint32_t pin;
} gpio_event_t;

extern QueueHandle_t gpio_evt_queue;

void gpio_init(void);

#endif