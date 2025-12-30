idf_component_register(
    SRCS "app_mdns.c"
    INCLUDE_DIRS "include"
    REQUIRES mdns esp_netif
)