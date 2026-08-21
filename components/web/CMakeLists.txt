idf_component_register(
    SRCS
        "http_server.c"
        "web_auth.c"
        "web_portal.c"
        "web_debug.c"

    INCLUDE_DIRS
        "include"
    REQUIRES
        esp_http_server
        esp_wifi
        nvs_flash
        json            
        esp_timer      
        lwip          
        esp_http_client 
        app_update
    
        wifi_manager
        app_mdns
        sync_service
        app  

    EMBED_TXTFILES
        "web_server/wifi_manager.html"
        "web_server/members.html"
        "web_server/settings.html"
        "web_server/style.css"
        "web_server/debug.html"
        "web_server/common.js"
        "web_server/login.html"
        
    EMBED_FILES
        "web_server/favicon.ico"
)