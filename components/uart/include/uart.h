#ifndef UART_H
#define UART_H

#include "driver/uart.h"
#include "esp_err.h"

#define UART_NUM UART_NUM_2
#define UART_TX_PIN 17
#define UART_RX_PIN 16
#define UART_BAUD_RATE 115200

void uart_init(uart_port_t uart_num, int tx_pin, int rx_pin, int baudrate);
#endif