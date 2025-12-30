#include "esp_http_client.h"

esp_err_t client_event_get_handler(esp_http_client_event_handle_t evt);
void generate_image(char *prompt);
void http_cli_fetch();
