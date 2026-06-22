#ifndef SPIFFS_MGR_H
#define SPIFFS_MGR_H

#include "esp_err.h"

esp_err_t SPIFFS_Manager_Mount(void);
void SPIFFS_Manager_Unmount(void);

#endif // SPIFFS_MGR_H