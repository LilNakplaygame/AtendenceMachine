idf_component_register(
    SRCS "mdns_helper.c"
    INCLUDE_DIRS "include"
    REQUIRES mdns esp_netif esp_wifi
)
