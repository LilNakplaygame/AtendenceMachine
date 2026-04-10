#include <stdio.h>
#include "TFT_spi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "TFT_gpio.h"
#include <string.h>
static const char *TAG = "TFT_SPI";

static spi_device_handle_t spi;
static spi_transaction_t trans;

SemaphoreHandle_t transmit_done_semaphore = NULL;

esp_err_t TFT_SPI_init()
{
    transmit_done_semaphore = xSemaphoreCreateBinary();
    spi_bus_config_t buscfg = {
        .mosi_io_num = TFT_MOSI,
        .miso_io_num = -1,
        .sclk_io_num = TFT_CLK,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = MAX_SPI_CHUNK_SIZE};
    spi_device_interface_config_t devcfg = {
        .clock_speed_hz = TFT_SPI_CLOCK_SPEED,
        .mode = 0,
        .spics_io_num = TFT_CS,
        .queue_size = 7};

    esp_err_t ret = spi_bus_initialize(SPI3_HOST, &buscfg, SPI_DMA_CH_AUTO);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Failed to initialize SPI bus: %s", esp_err_to_name(ret));
        return ret;
    }

    ret = spi_bus_add_device(SPI3_HOST, &devcfg, &spi);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Failed to add SPI device: %s", esp_err_to_name(ret));
        return ret;
    }
    ESP_LOGI(TAG, "TFT SPI initialized successfully @ %d Hz", TFT_SPI_CLOCK_SPEED);
    return ret;
}

esp_err_t TFT_SPI_transmit(const uint8_t *data, size_t len)
{
    if (len == 0)
        return ESP_OK;
    if (data == NULL)
        return ESP_ERR_INVALID_ARG;

    spi_transaction_t t;
    memset(&t, 0, sizeof(t));
    t.length = len * 8;
    t.tx_buffer = data;
    esp_err_t ret = spi_device_transmit(spi, &t);
    return ret;
}

esp_err_t TFT_SPI_queue_transmit(const uint8_t *data, size_t len)
{
    if (len == 0)
        return ESP_OK;
    if (data == NULL)
        return ESP_ERR_INVALID_ARG;

    memset(&trans, 0, sizeof(trans));
    trans.length = len * 8;
    trans.tx_buffer = data;
    esp_err_t ret = spi_device_queue_trans(spi, &trans, portMAX_DELAY);
    return ret;
}

esp_err_t TFT_SPI_Wait_And_Cleanup()
{
    spi_transaction_t *rtrans;
    esp_err_t ret = spi_device_get_trans_result(spi, &rtrans, portMAX_DELAY);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "SPI Wait Failed");
    }
    return ret;
}