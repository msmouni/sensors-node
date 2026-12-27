#ifndef SENSORS_WIFI_H
#define SENSORS_WIFI_H

#include <stdbool.h>

/* Connect to the WiFi network of the settings, and stay connected to it in the background.
 * Returns once connected, after CONFIG_WIFI_MAXIMUM_RETRY failures, or if the setup network is
 * open.
 *
 * The setup network is an access point giving access to the settings page. It is opened when there
 * is no WiFi network in the settings, when it can't be reached, or after 3 quick resets. */
void wifi_start(void);

bool wifi_is_connected(void);

/* The OLED then shows how to connect to the setup network */
bool wifi_is_setup_open(void);

#endif /* SENSORS_WIFI_H */
