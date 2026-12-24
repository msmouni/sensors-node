#ifndef SENORS_MQTT_H
#define SENORS_MQTT_H

#include "data.h"
#include <stdbool.h>

int mqtt_app_start(void);

bool mqtt_is_connected(void);

/* Returns -1 if nothing was published (not connected, or no valid measurement) */
int mqtt_publish_sensor(const sensor_data_t *data);

#endif /* SENORS_MQTT_H */
