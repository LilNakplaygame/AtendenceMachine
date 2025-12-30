idf_component_register(
    SRCS "app.c"
    INCLUDE_DIRS "include" 
    REQUIRES
        log
        freertos
        nvs_flash
        json           
        
        pn532
        as608_service
        app_button
        wifi_manager         
        app_mdns
        sync_service
        app
        littlefs_loggers
        http_client  
        web
)