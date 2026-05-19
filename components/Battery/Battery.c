#include "Battery.h"
#include "esp_log.h"
#include "esp_adc/adc_cali_scheme.h"

static const char *TAG = "ADC_VOLT_COMP";

// Hàm nội bộ hỗ trợ khởi tạo Cali
static bool local_cali_init(adc_unit_t unit, adc_atten_t atten, adc_cali_handle_t *out_handle)
{
    adc_cali_handle_t handle = NULL;
    esp_err_t ret = ESP_FAIL;
    bool calibrated = false;

#if ADC_CALI_SCHEME_CURVE_FITTING_SUPPORTED
    if (!calibrated)
    {
        adc_cali_curve_fitting_config_t cali_config = {
            .unit_id = unit,
            .atten = atten,
            .bitwidth = ADC_BITWIDTH_DEFAULT,
        };
        ret = adc_cali_create_scheme_curve_fitting(&cali_config, &handle);
        if (ret == ESP_OK)
            calibrated = true;
    }
#endif

#if ADC_CALI_SCHEME_LINE_FITTING_SUPPORTED
    if (!calibrated)
    {
        adc_cali_line_fitting_config_t cali_config = {
            .unit_id = unit,
            .atten = atten,
            .bitwidth = ADC_BITWIDTH_DEFAULT,
        };
        ret = adc_cali_create_scheme_line_fitting(&cali_config, &handle);
        if (ret == ESP_OK)
            calibrated = true;
    }
#endif

    *out_handle = handle;
    return calibrated;
}

// HÀM 1: KHỞI TẠO
esp_err_t adc_voltage_init(adc_voltage_dev_t *dev, adc_unit_t unit, adc_channel_t channel, adc_atten_t atten)
{
    if (dev == NULL)
        return ESP_ERR_INVALID_ARG;

    dev->channel = channel;
    dev->cali_handle = NULL;
    dev->has_cali = false;

    // 1. Khởi tạo Unit
    adc_oneshot_unit_init_cfg_t init_config = {
        .unit_id = unit,
        .clk_src = ADC_DIGI_CLK_SRC_DEFAULT,
    };
    esp_err_t ret = adc_oneshot_new_unit(&init_config, &dev->adc_handle);
    if (ret != ESP_OK)
        return ret;

    // 2. Khởi tạo Channel
    adc_oneshot_chan_cfg_t config = {
        .bitwidth = ADC_BITWIDTH_DEFAULT,
        .atten = atten,
    };
    ret = adc_oneshot_config_channel(dev->adc_handle, channel, &config);
    if (ret != ESP_OK)
    {
        adc_oneshot_del_unit(dev->adc_handle);
        return ret;
    }

    // 3. Khởi tạo bộ Calibration
    dev->has_cali = local_cali_init(unit, atten, &dev->cali_handle);
    if (dev->has_cali)
    {
        ESP_LOGI(TAG, "Khoi tao Calibration thanh cong cho Channel %d", channel);
    }
    else
    {
        ESP_LOGW(TAG, "Chip khong ho tro hoac thieu eFuse Cali, se dung cong thuc thien van!");
    }

    return ESP_OK;
}

// HÀM 2: ĐỌC GIÁ TRỊ (GỌI TRONG LOOP)
int adc_voltage_read_mv(adc_voltage_dev_t *dev)
{
    if (dev == NULL || dev->adc_handle == NULL)
        return -1;

    int raw_val = 0;
    int voltage_mv = -1;

    // Đọc giá trị thô từ phần cứng đã cấu hình sẵn
    if (adc_oneshot_read(dev->adc_handle, dev->channel, &raw_val) == ESP_OK)
    {
        if (dev->has_cali)
        {
            // Có cali phần cứng -> Ép ra Volt chuẩn
            if (adc_cali_raw_to_voltage(dev->cali_handle, raw_val, &voltage_mv) != ESP_OK)
            {
                voltage_mv = -1;
            }
        }
        else
        {
            // Không có cali -> Tính toán toán học thô (Sai số ~100mV tùy chip)
            voltage_mv = (raw_val * 3300) / 4095;
        }
    }
    return voltage_mv;
}

// HÀM PHỤ: GIẢI PHÓNG
void adc_voltage_deinit(adc_voltage_dev_t *dev)
{
    if (dev == NULL)
        return;
    if (dev->has_cali && dev->cali_handle)
    {
#if ADC_CALI_SCHEME_CURVE_FITTING_SUPPORTED
        adc_cali_delete_scheme_curve_fitting(dev->cali_handle);
#elif ADC_CALI_SCHEME_LINE_FITTING_SUPPORTED
        adc_cali_delete_scheme_line_fitting(dev->cali_handle);
#endif
    }
    if (dev->adc_handle)
    {
        adc_oneshot_del_unit(dev->adc_handle);
    }
    ESP_LOGI(TAG, "Da deinit xoa tài nguyen ADC.");
}