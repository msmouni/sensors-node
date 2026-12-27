#include "settings.h"

#include "esp_log.h"
#include "esp_mac.h"
#include "esp_random.h"
#include "nvs.h"
#include "sdkconfig.h"
#include <stddef.h>
#include <stdio.h>

#define NVS_NAMESPACE "settings"
#define GENERATED_PASSWORD_LENGTH 10

static const char *TAG = "settings";

static settings_t current;
static char node_name[sizeof("sensors-node-XXXX")];

/* Texts of settings_t, and their keys in NVS (at most 15 characters) */
#define TEXT(key, field) {key, offsetof(settings_t, field), sizeof(current.field)}
static const struct {
    const char *key;
    size_t offset;
    size_t size;
} TEXTS[] = {
    TEXT("wifi_ssid", wifi_ssid),       TEXT("wifi_pass", wifi_password),
    TEXT("mqtt_host", mqtt_host),       TEXT("mqtt_user", mqtt_user),
    TEXT("mqtt_pass", mqtt_password),   TEXT("mqtt_topic", mqtt_topic),
    TEXT("admin_pass", admin_password),
};
#define TEXT_COUNT (sizeof(TEXTS) / sizeof(TEXTS[0]))

static void generate_password(char *password)
{
    /* Without the characters that look alike on the OLED */
    static const char CHARS[] = "abcdefghijkmnpqrstuvwxyz23456789";

    for (int i = 0; i < GENERATED_PASSWORD_LENGTH; i++)
        password[i] = CHARS[esp_random() % (sizeof(CHARS) - 1)];
    password[GENERATED_PASSWORD_LENGTH] = '\0';
}

void settings_init(void)
{
    uint8_t mac[6];
    ESP_ERROR_CHECK(esp_read_mac(mac, ESP_MAC_WIFI_STA));
    snprintf(node_name, sizeof(node_name), "sensors-node-%02X%02X", mac[4], mac[5]);

    current = (settings_t){
        .wifi_ssid = CONFIG_WIFI_SSID,
        .wifi_password = CONFIG_WIFI_PASSWORD,
        .mqtt_host = CONFIG_HOST_IP_ADDR,
        .mqtt_port = CONFIG_HOST_PORT,
        .mqtt_user = CONFIG_MQTT_USER,
        .mqtt_password = CONFIG_MQTT_PASSWORD,
        .mqtt_topic = CONFIG_MQTT_TOPIC,
        .publish_period_s = CONFIG_SENSOR_PUBLISH_PERIOD_MS / 1000,
    };

    nvs_handle_t nvs;
    ESP_ERROR_CHECK(nvs_open(NVS_NAMESPACE, NVS_READWRITE, &nvs));

    /* The values missing in NVS are not changed */
    for (size_t i = 0; i < TEXT_COUNT; i++) {
        size_t size = TEXTS[i].size;
        nvs_get_str(nvs, TEXTS[i].key, (char *)&current + TEXTS[i].offset, &size);
    }
    nvs_get_u16(nvs, "mqtt_port", &current.mqtt_port);
    nvs_get_u32(nvs, "period_s", &current.publish_period_s);

    if (!current.admin_password[0]) {
        generate_password(current.admin_password);
        ESP_ERROR_CHECK(nvs_set_str(nvs, "admin_pass", current.admin_password));
        ESP_ERROR_CHECK(nvs_commit(nvs));
        ESP_LOGW(TAG, "Generated the administration password: %s", current.admin_password);
    }

    nvs_close(nvs);
}

const settings_t *settings_get(void) { return &current; }

esp_err_t settings_save(const settings_t *s)
{
    nvs_handle_t nvs;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &nvs);
    if (err != ESP_OK)
        return err;

    for (size_t i = 0; i < TEXT_COUNT && err == ESP_OK; i++)
        err = nvs_set_str(nvs, TEXTS[i].key, (const char *)s + TEXTS[i].offset);
    if (err == ESP_OK)
        err = nvs_set_u16(nvs, "mqtt_port", s->mqtt_port);
    if (err == ESP_OK)
        err = nvs_set_u32(nvs, "period_s", s->publish_period_s);
    if (err == ESP_OK)
        err = nvs_commit(nvs);

    nvs_close(nvs);
    return err;
}

const char *settings_node_name(void) { return node_name; }
