#ifndef GPIO_H
#define GPIO_H

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "driver/gpio.h"

#define AS608_IRQ_Pin GPIO_NUM_18
#define ENROLL_PIN GPIO_NUM_19
#define EMPTY_PIN GPIO_NUM_21

#define BIT_IRQ (1 << 0)
#define BIT_ENROLL (1 << 1)
#define BIT_EMPTY (1 << 2)
#define BIT_DIS_SEARCH (1 << 3)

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

void gpio_init(EventGroupHandle_t app_events);

#endif