idf_component_register(
    SRCS "app_sensors.c" "app_ui.c" "app.c"
    INCLUDE_DIRS "include" 
    REQUIRES
        log
        freertos
        nvs_flash
        json           
        
        pn532
        as608
        app_button
        wifi_manager         
        app_mdns
        sync_service
        app
        littlefs_loggers
        http_client  
        web
        TFT
        wifi_station 
        SDcard
        PNG_converter 
        audio 
        W25Q 
        esp_driver_dac
        bsp_data_spi_bus
        Battery
        qrcode
        spiffs_mgr
)