set(WEB_DIR ${CMAKE_CURRENT_SOURCE_DIR}/web_server)

set(WEB_ASSETS
    ${WEB_DIR}/wifi_manager.html
    ${WEB_DIR}/members.html
    ${WEB_DIR}/style.css
    ${WEB_DIR}/favicon.ico
)

idf_component_register(
    SRCS "http_server.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_http_server esp_wifi nvs_flash mywifi app_logic
    EMBED_FILES ${WEB_ASSETS}
)