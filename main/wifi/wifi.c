#include "wifi.h"

#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"
#include "settings.h"
#include "ssd1306.h"
#include "web.h"
#include <string.h>

/* Delay between connection attempts once the fast retries are used up */
#define RECONNECT_DELAY_MS 5000
/* Attempts change the channel of the setup network, which disturbs its clients */
#define RECONNECT_DELAY_SETUP_MS 30000

/* Time without connection before opening the setup network */
#define SETUP_DELAY_MS 60000
/* Time the setup network stays open when it was asked for */
#define SETUP_REQUESTED_MS (10 * 60 * 1000)

/* Resets are counted if they are closer than this */
#define QUICK_RESET_MS 5000
#define QUICK_RESET_COUNT 3

static const char *TAG = "wifi";

extern ssd1306_t oled;

static volatile bool connected = false;  /* with an IP address */
static volatile bool connecting = false; /* from the attempt until it fails, or the link is lost */
static volatile bool setup_open = false;
static volatile bool ready = false; /* the startup can continue */

static void event_handler(void *arg, esp_event_base_t event_base, int32_t event_id,
                          void *event_data)
{
    if (event_base == WIFI_EVENT) {
        wifi_event_sta_disconnected_t *event = event_data;
        ESP_LOGI(TAG, "Not connected, reason %d", event->reason);
        connected = false;
        connecting = false;
    } else {
        ip_event_got_ip_t *event = event_data;
        ESP_LOGI(TAG, "Connected, settings on http://" IPSTR, IP2STR(&event->ip_info.ip));
        connected = true;
    }
}

/* ================= SETUP NETWORK ================= */

static void setup_set_open(bool open)
{
    esp_err_t err = esp_wifi_set_mode(open ? WIFI_MODE_APSTA : WIFI_MODE_STA);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to change the WiFi mode: %s", esp_err_to_name(err));
        return;
    }

    setup_open = open;
    if (!open) {
        ESP_LOGI(TAG, "Setup network closed");
        return;
    }

    const char *password = settings_get()->admin_password;
    ESP_LOGW(TAG, "Setup network open: %s, password %s, http://192.168.4.1 (user admin)",
             settings_node_name(), password);

    /* A long password, chosen by the user, is cut */
    char line[SSD1306_CHARS_PER_LINE + 1];
    snprintf(line, sizeof(line), "Pass:%.*s", (int)sizeof(line) - 6, password);

    ssd1306_draw_line(&oled, 0, settings_node_name());
    ssd1306_draw_line(&oled, 1, line);
    ssd1306_draw_line(&oled, 2, "http://192.168.4.1");
    ssd1306_draw_line(&oled, 3, "Login: admin");
}

/* ================= QUICK RESETS ================= */

/* The BOOT button can't be used to ask for the setup network: its pin is also the I2C clock */

static void save_reset_count(uint8_t count)
{
    nvs_handle_t nvs;
    if (nvs_open("wifi", NVS_READWRITE, &nvs) != ESP_OK)
        return;

    nvs_set_u8(nvs, "resets", count);
    nvs_commit(nvs);
    nvs_close(nvs);
}

static bool setup_requested(void)
{
    uint8_t count = 0;
    nvs_handle_t nvs;
    if (nvs_open("wifi", NVS_READONLY, &nvs) == ESP_OK) {
        nvs_get_u8(nvs, "resets", &count);
        nvs_close(nvs);
    }

    /* Not the restarts made by the firmware, or its crashes */
    esp_reset_reason_t reason = esp_reset_reason();
    if (reason == ESP_RST_POWERON || reason == ESP_RST_EXT || reason == ESP_RST_USB)
        count++;
    else
        count = 0;

    bool requested = count >= QUICK_RESET_COUNT;
    save_reset_count(requested ? 0 : count);

    return requested;
}

/* ================= CONNECTION ================= */

static void wifi_task(void *arg)
{
    const bool requested = setup_requested();
    const bool configured = settings_get()->wifi_ssid[0];
    bool resets_cleared = false;
    int attempts = 0;
    int64_t next_attempt = 0;
    int64_t last_connected = 0;

    if (requested || !configured)
        setup_set_open(true);

    while (1) {
        int64_t now = esp_timer_get_time() / 1000;

        if (!resets_cleared && now > QUICK_RESET_MS) {
            save_reset_count(0);
            resets_cleared = true;
        }

        if (connected) {
            last_connected = now;
            attempts = 0;
            if (setup_open && !web_is_in_use() && !(requested && now < SETUP_REQUESTED_MS))
                setup_set_open(false);
        } else {
            if (!setup_open && now - last_connected > SETUP_DELAY_MS)
                setup_set_open(true);

            if (configured && !connecting && now >= next_attempt &&
                !(setup_open && web_is_in_use())) {
                connecting = true;
                if (esp_wifi_connect() != ESP_OK)
                    connecting = false;
                if (attempts <= CONFIG_WIFI_MAXIMUM_RETRY)
                    attempts++;

                next_attempt = now + (setup_open ? RECONNECT_DELAY_SETUP_MS
                                      : attempts > CONFIG_WIFI_MAXIMUM_RETRY ? RECONNECT_DELAY_MS
                                                                             : 0);
            }
        }

        if (connected || setup_open || (attempts > CONFIG_WIFI_MAXIMUM_RETRY && !connecting))
            ready = true;

        vTaskDelay(pdMS_TO_TICKS(200));
    }
}

void wifi_start(void)
{
    const settings_t *settings = settings_get();

    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_t *sta = esp_netif_create_default_wifi_sta();
    esp_netif_create_default_wifi_ap();
    ESP_ERROR_CHECK(esp_netif_set_hostname(sta, settings_node_name()));

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));
    /* The settings are the only copy of the passwords */
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));

    ESP_ERROR_CHECK(
        esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, &event_handler, NULL));
    ESP_ERROR_CHECK(
        esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, &event_handler, NULL));

    wifi_config_t sta_config = {
        .sta =
            {
                .threshold.authmode =
                    settings->wifi_password[0] ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN,
                .pmf_cfg = {.capable = true, .required = false},
            },
    };
    /* Not terminated when they have the maximum length */
    memcpy(sta_config.sta.ssid, settings->wifi_ssid, strlen(settings->wifi_ssid));
    memcpy(sta_config.sta.password, settings->wifi_password, strlen(settings->wifi_password));

    wifi_config_t ap_config = {
        .ap =
            {
                .authmode = WIFI_AUTH_WPA2_PSK,
                .max_connection = 4,
                .pmf_cfg = {.capable = true, .required = false},
            },
    };
    strcpy((char *)ap_config.ap.ssid, settings_node_name());
    strcpy((char *)ap_config.ap.password, settings->admin_password);

    /* The access point is configured before the start, so that it is never open without password */
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_APSTA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &sta_config));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &ap_config));
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_start());

    xTaskCreate(wifi_task, "wifi_task", 4096, NULL, 5, NULL);

    while (!ready)
        vTaskDelay(pdMS_TO_TICKS(100));
}

bool wifi_is_connected(void) { return connected; }

bool wifi_is_setup_open(void) { return setup_open; }
