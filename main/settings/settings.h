#ifndef SENSORS_SETTINGS_H
#define SENSORS_SETTINGS_H

#include "esp_err.h"
#include <stdint.h>

/* Limits of WPA2, as the administration password is also the one of the setup network */
#define SETTINGS_WPA_PASSWORD_MIN 8
#define SETTINGS_WPA_PASSWORD_MAX 63

typedef struct {
    char wifi_ssid[33];     /* empty if not configured */
    char wifi_password[65]; /* empty for an open network */
    char mqtt_host[64];     /* IP address or DNS name */
    uint16_t mqtt_port;
    char mqtt_user[33]; /* empty to connect without login */
    char mqtt_password[65];
    char mqtt_topic[65];
    uint32_t publish_period_s;
    char admin_password[SETTINGS_WPA_PASSWORD_MAX + 1];
} settings_t;

/* Load the settings from NVS. The ones never saved have the value set in menuconfig, except the
 * administration password, which is generated on the first start. */
void settings_init(void);

/* Doesn't change until the next start, even after settings_save() */
const settings_t *settings_get(void);

/* Used from the next start */
esp_err_t settings_save(const settings_t *settings);

/* Name of this board: sensors-node-XXXX */
const char *settings_node_name(void);

#endif /* SENSORS_SETTINGS_H */
