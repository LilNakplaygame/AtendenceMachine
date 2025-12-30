idf_component_register(
    SRCS "as608_driver.c" "as608_service.c"
    INCLUDE_DIRS "include"
    REQUIRES driver esp_timer log)
