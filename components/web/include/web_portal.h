#ifndef WEB_PORTAL_H
#define WEB_PORTAL_H

#include "esp_err.h"
#include <stdbool.h>

#ifdef __cplusplus
extern "C"
{
#endif

    esp_err_t web_portal_init(void);

    esp_err_t web_portal_open(void);

    esp_err_t web_portal_close(void);

    void web_portal_kick(void);

    bool web_portal_is_open(void);

#ifdef __cplusplus
}
#endif

#endif // WEB_PORTAL_H