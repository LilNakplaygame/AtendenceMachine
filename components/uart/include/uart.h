#ifndef UART_H
#define UART_H

#include "driver/uart.h"
#include "esp_err.h"

#define AS608_UART_TX_PIN 17
#define AS608_UART_RX_PIN 16
#define AS608_UART_BAUDRATE 115200

void uart_init(uart_port_t uart_num, int tx_pin, int rx_pin, int baudrate);
#endif