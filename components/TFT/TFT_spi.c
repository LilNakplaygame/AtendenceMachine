#include <stdio.h>
#include "TFT_spi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "TFT_gpio.h"
#include <string.h>
static const char *TAG = "SPI";

spi_device_handle_t spi;

SemaphoreHandle_t spi_transmit_done_semaphore_handle;

esp_err_t TFT_SPI_init()
{
    spi_transmit_done_semaphore_handle = xSemaphoreCreateBinary();
    spi_bus_config_t buscfg = {
        .mosi_io_num = TFT_MOSI,
        .miso_io_num = -1,
        .sclk_io_num = TFT_CLK,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = MAX_SPI_CHUNK_SIZE};
    spi_device_interface_config_t devcfg = {
        .clock_speed_hz = 20 * 1000 * 1000,
        .mode = 0,
        .spics_io_num = -1,
        .queue_size = 7};
    esp_err_t ret = spi_bus_initialize(VSPI_HOST, &buscfg, SPI_DMA_CH1);
    ESP_ERROR_CHECK(ret);
    ret = spi_bus_add_device(VSPI_HOST, &devcfg, &spi);
    ESP_ERROR_CHECK(ret);
    ESP_LOGI(TAG, "Cau hinh TFT SPI thanh cong!");
    return ret;
}

esp_err_t TFT_SPI_transmit(const uint8_t *data, size_t len)
{
    if (len == 0)
    {
        ESP_LOGI(TAG, " do dai data bang 0");
        return ESP_OK;
    }

    spi_transaction_t t;
    memset(&t, 0, sizeof(t));
    t.length = len * 8;
    t.tx_buffer = data;
    t.user = (void *)1;
    spi_device_acquire_bus(spi, portMAX_DELAY);
    esp_err_t ret = spi_device_transmit(spi, &t);
    spi_device_release_bus(spi);
    return ret;
}

// void TFT_SPI_transmit_DMA(const uint8_t *data, size_t len)
// {
//     if (len == 0)
//     {
//         return;
//     }

//     spi_transaction_t t;
//     memset(&t, 0, sizeof(t));
//     t.length = len * 8;
//     t.tx_buffer = data;
//     t.user = (void *)1;

//     esp_err_t ret = spi_device_queue_trans(spi, &t, portMAX_DELAY);
//     ESP_ERROR_CHECK(ret);
// }

// void IRAM_ATTR post_transaction_callback(spi_transaction_t *trans)
// {
//     BaseType_t xHigherPriorityTaskWoken = pdFALSE;
//     xSemaphoreGiveFromISR(spi_transmit_done_semaphore_handle, &xHigherPriorityTaskWoken);
//     if (xHigherPriorityTaskWoken)
//     {
//         portYIELD_FROM_ISR();
//     }
// }

// void TFT_SPI_wait_for_DMA_transfer()
// {
//     xSemaphoreTake(spi_transmit_done_semaphore_handle, portMAX_DELAY);
// }