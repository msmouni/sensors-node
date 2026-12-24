#ifndef ESP_SENSORS_H
#define ESP_SENSORS_H

#include "driver/i2c_master.h"
#include "ssd1306.h"

extern ssd1306_t oled;

void sensors_init(i2c_master_bus_handle_t bus);
void sensor_task(void *arg);

#endif /* ESP_SENSORS_H */
