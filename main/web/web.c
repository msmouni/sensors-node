#include "web.h"

#include "cJSON.h"
#include "esp_app_desc.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "mbedtls/base64.h"
#include "mqtt.h"
#include "settings.h"
#include "wifi.h"
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <sys/param.h>

#define USER "admin"
#define MAX_BODY_SIZE 1024
#define MIN_PERIOD_S 5
#define MAX_PERIOD_S 86400
/* The page is in use if it was requested more recently than this */
#define IDLE_MS (2 * 60 * 1000)
#define OTA_BUFFER_SIZE 4096
/* A new firmware is confirmed once the web server has run this long */
#define CONFIRM_DELAY_US (60 * 1000 * 1000)

static const char *TAG = "web";

extern const char index_html_start[] asm("_binary_index_html_start");
extern const char index_html_end[] asm("_binary_index_html_end");

static char authorization[128]; /* expected header */
static _Atomic int64_t last_request_ms;

bool web_is_in_use(void)
{
    return last_request_ms && esp_timer_get_time() / 1000 - last_request_ms < IDLE_MS;
}

/* ================= LOGIN ================= */

static void init_authorization(void)
{
    char login[sizeof(USER) + sizeof(settings_get()->admin_password)];
    int length = snprintf(login, sizeof(login), USER ":%s", settings_get()->admin_password);

    size_t prefix = strlen(strcpy(authorization, "Basic "));
    size_t written;
    ESP_ERROR_CHECK(mbedtls_base64_encode((unsigned char *)authorization + prefix,
                                          sizeof(authorization) - prefix, &written,
                                          (const unsigned char *)login, length));
}

/* If the login is not valid, sends the response and returns false */
static bool check_login(httpd_req_t *req)
{
    /* Zero filled, so that the comparison always takes the same time */
    char header[sizeof(authorization)] = "";
    unsigned char difference = 0;

    esp_err_t err = httpd_req_get_hdr_value_str(req, "Authorization", header, sizeof(header));
    for (size_t i = 0; i < sizeof(header); i++)
        difference |= header[i] ^ authorization[i];

    if (err == ESP_OK && difference == 0) {
        last_request_ms = esp_timer_get_time() / 1000;
        return true;
    }

    if (err != ESP_ERR_NOT_FOUND) {
        ESP_LOGW(TAG, "Wrong login");
        vTaskDelay(pdMS_TO_TICKS(1000)); /* slows down password guessing */
    }

    httpd_resp_set_hdr(req, "WWW-Authenticate", "Basic realm=\"sensors-node\", charset=\"UTF-8\"");
    httpd_resp_send_err(req, HTTPD_401_UNAUTHORIZED, "Login required");
    return false;
}

/* ================= HANDLERS ================= */

static esp_err_t send_json(httpd_req_t *req, cJSON *json)
{
    char *text = cJSON_PrintUnformatted(json);
    cJSON_Delete(json);
    if (!text)
        return httpd_resp_send_500(req);

    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    esp_err_t err = httpd_resp_sendstr(req, text);
    cJSON_free(text);
    return err;
}

static esp_err_t get_page(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    /* The settings can't be changed by a click in a frame of another site */
    httpd_resp_set_hdr(req, "X-Frame-Options", "DENY");
    return httpd_resp_send(req, index_html_start, index_html_end - index_html_start);
}

static esp_err_t get_status(httpd_req_t *req)
{
    char ip[16] = "";
    int rssi = 0;
    bool connected = wifi_is_connected();
    if (connected) {
        esp_netif_ip_info_t info = {0};
        esp_netif_get_ip_info(esp_netif_get_handle_from_ifkey("WIFI_STA_DEF"), &info);
        snprintf(ip, sizeof(ip), IPSTR, IP2STR(&info.ip));
        esp_wifi_sta_get_rssi(&rssi);
    }

    cJSON *json = cJSON_CreateObject();
    cJSON_AddStringToObject(json, "name", settings_node_name());
    cJSON_AddStringToObject(json, "version", esp_app_get_description()->version);
    cJSON_AddNumberToObject(json, "uptime_s", esp_timer_get_time() / 1000000);
    cJSON_AddBoolToObject(json, "wifi_connected", connected);
    cJSON_AddStringToObject(json, "ip", ip);
    cJSON_AddNumberToObject(json, "rssi", rssi);
    cJSON_AddBoolToObject(json, "mqtt_connected", mqtt_is_connected());
    return send_json(req, json);
}

/* The passwords are never sent, only whether there is one */
static esp_err_t get_settings(httpd_req_t *req)
{
    const settings_t *s = settings_get();
    cJSON *json = cJSON_CreateObject();
    cJSON_AddStringToObject(json, "wifi_ssid", s->wifi_ssid);
    cJSON_AddBoolToObject(json, "wifi_password_set", s->wifi_password[0]);
    cJSON_AddStringToObject(json, "mqtt_host", s->mqtt_host);
    cJSON_AddNumberToObject(json, "mqtt_port", s->mqtt_port);
    cJSON_AddStringToObject(json, "mqtt_user", s->mqtt_user);
    cJSON_AddBoolToObject(json, "mqtt_password_set", s->mqtt_password[0]);
    cJSON_AddStringToObject(json, "mqtt_topic", s->mqtt_topic);
    cJSON_AddNumberToObject(json, "publish_period_s", s->publish_period_s);
    return send_json(req, json);
}

/* Returns false if the value is not a string, or is too long. Not changed if not in the JSON. */
static bool read_string(const cJSON *json, const char *name, char *value, size_t size)
{
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(json, name);
    if (!item)
        return true;
    if (!cJSON_IsString(item) || strlen(item->valuestring) >= size)
        return false;

    strcpy(value, item->valuestring);
    return true;
}

static bool read_integer(const cJSON *json, const char *name, int min, int max, int *value)
{
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(json, name);
    if (!item)
        return true;
    if (!cJSON_IsNumber(item) || item->valuedouble < min || item->valuedouble > max ||
        item->valuedouble != item->valueint)
        return false;

    *value = item->valueint;
    return true;
}

/* 8 to 63 printable ASCII characters */
static bool is_wpa_password(const char *password)
{
    size_t length = strlen(password);

    for (size_t i = 0; i < length; i++) {
        if (password[i] < ' ' || password[i] > '~')
            return false;
    }

    return length >= SETTINGS_WPA_PASSWORD_MIN && length <= SETTINGS_WPA_PASSWORD_MAX;
}

static bool is_wpa_key(const char *key)
{
    return strlen(key) == 64 && strspn(key, "0123456789abcdefABCDEF") == 64;
}

/* Apply the JSON to the settings. Returns the error to show, or NULL. */
static const char *update_settings(settings_t *s, const cJSON *json)
{
    int port = s->mqtt_port;
    int period = s->publish_period_s;

    if (!cJSON_IsObject(json))
        return "Invalid request";

    if (!read_string(json, "wifi_ssid", s->wifi_ssid, sizeof(s->wifi_ssid)) || !s->wifi_ssid[0])
        return "The WiFi network must have 1 to 32 characters";
    if (!read_string(json, "wifi_password", s->wifi_password, sizeof(s->wifi_password)) ||
        (s->wifi_password[0] && !is_wpa_password(s->wifi_password) &&
         !is_wpa_key(s->wifi_password)))
        return "The WiFi password must have 8 to 63 characters";
    if (strcmp(s->wifi_ssid, settings_get()->wifi_ssid) != 0 &&
        !cJSON_HasObjectItem(json, "wifi_password"))
        return "Enter the password of the new WiFi network";

    if (!read_string(json, "mqtt_host", s->mqtt_host, sizeof(s->mqtt_host)) || !s->mqtt_host[0] ||
        s->mqtt_host[strspn(s->mqtt_host, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ"
                                          "0123456789.-_")])
        return "The broker must be an IP address or a host name";
    if (!read_integer(json, "mqtt_port", 1, 65535, &port))
        return "The port must be between 1 and 65535";
    if (!read_string(json, "mqtt_user", s->mqtt_user, sizeof(s->mqtt_user)))
        return "The MQTT user must have up to 32 characters";
    if (!read_string(json, "mqtt_password", s->mqtt_password, sizeof(s->mqtt_password)))
        return "The MQTT password must have up to 64 characters";
    if (!s->mqtt_user[0])
        s->mqtt_password[0] = '\0';
    if (!read_string(json, "mqtt_topic", s->mqtt_topic, sizeof(s->mqtt_topic)) ||
        !s->mqtt_topic[0] || strpbrk(s->mqtt_topic, "+#"))
        return "The topic must have 1 to 64 characters, without + or #";
    if (!read_integer(json, "publish_period_s", MIN_PERIOD_S, MAX_PERIOD_S, &period))
        return "The period must be between 5 and 86400 seconds";

    if (!read_string(json, "admin_password", s->admin_password, sizeof(s->admin_password)) ||
        !is_wpa_password(s->admin_password))
        return "The password of this page must have 8 to 63 characters, without accents";

    s->mqtt_port = port;
    s->publish_period_s = period;
    return NULL;
}

/* To check in all POST handlers, with a type that browsers don't let other sites send, even though
 * they would add the login */
static bool has_content_type(httpd_req_t *req, const char *expected)
{
    char type[32] = "";
    httpd_req_get_hdr_value_str(req, "Content-Type", type, sizeof(type));
    return strcmp(type, expected) == 0;
}

static esp_err_t send_and_restart(httpd_req_t *req, const char *message)
{
    ESP_LOGI(TAG, "%s", message);
    httpd_resp_sendstr(req, message);
    vTaskDelay(pdMS_TO_TICKS(1000)); /* leaves time to send the response */
    esp_restart();
}

static esp_err_t post_settings(httpd_req_t *req)
{
    if (!has_content_type(req, "application/json"))
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST,
                                   "The content type must be application/json");

    if (req->content_len > MAX_BODY_SIZE)
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Request too long");

    char *body = malloc(req->content_len + 1);
    if (!body)
        return httpd_resp_send_500(req);

    size_t received = 0;
    while (received < req->content_len) {
        int ret = httpd_req_recv(req, body + received, req->content_len - received);
        if (ret <= 0) {
            free(body);
            return ESP_FAIL; /* closes the connection */
        }
        received += ret;
    }

    settings_t settings = *settings_get();
    cJSON *json = cJSON_ParseWithLength(body, received);
    const char *error = update_settings(&settings, json);
    cJSON_Delete(json);
    free(body);
    if (error)
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, error);

    esp_err_t err = settings_save(&settings);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to save the settings: %s", esp_err_to_name(err));
        return httpd_resp_send_500(req);
    }

    return send_and_restart(req, "Settings saved, restarting");
}

/* ================= FIRMWARE UPDATE ================= */

/* Writes the firmware of the request to the partition. Returns ESP_ERR_TIMEOUT if it was not fully
 * received. */
static esp_err_t receive_firmware(httpd_req_t *req, const esp_partition_t *partition)
{
    char *buffer = malloc(OTA_BUFFER_SIZE);
    if (!buffer)
        return ESP_ERR_NO_MEM;

    esp_ota_handle_t ota;
    esp_err_t err = esp_ota_begin(partition, OTA_WITH_SEQUENTIAL_WRITES, &ota);
    if (err != ESP_OK) {
        free(buffer);
        return err;
    }

    size_t remaining = req->content_len;
    while (remaining > 0 && err == ESP_OK) {
        int received = httpd_req_recv(req, buffer, MIN(remaining, OTA_BUFFER_SIZE));
        if (received > 0) {
            err = esp_ota_write(ota, buffer, received);
            remaining -= received;
        } else {
            err = ESP_ERR_TIMEOUT;
        }
    }
    free(buffer);

    if (err != ESP_OK) {
        esp_ota_abort(ota);
        return err;
    }

    return esp_ota_end(ota); /* checks the image */
}

static esp_err_t post_firmware(httpd_req_t *req)
{
    if (!has_content_type(req, "application/octet-stream"))
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST,
                                   "The content type must be application/octet-stream");

    const esp_partition_t *partition = esp_ota_get_next_update_partition(NULL);
    if (!partition) {
        ESP_LOGE(TAG, "No partition for the update");
        return httpd_resp_send_500(req);
    }
    if (req->content_len == 0 || req->content_len > partition->size)
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid firmware size");

    ESP_LOGI(TAG, "Receiving a firmware of %u bytes", (unsigned)req->content_len);
    esp_err_t err = receive_firmware(req, partition);

    esp_app_desc_t app;
    if (err == ESP_OK)
        err = esp_ota_get_partition_description(partition, &app);

    if (err != ESP_OK)
        ESP_LOGE(TAG, "Update failed: %s", esp_err_to_name(err));
    switch (err) {
    case ESP_OK:
        break;
    case ESP_ERR_TIMEOUT:
        return ESP_FAIL; /* closes the connection */
    case ESP_ERR_OTA_ROLLBACK_INVALID_STATE:
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST,
                                   "The last update is not confirmed yet, try again in a minute");
    case ESP_ERR_OTA_VALIDATE_FAILED:
    case ESP_ERR_NOT_FOUND: /* no description */
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "This is not a valid firmware");
    default:
        return httpd_resp_send_500(req);
    }

    if (strncmp(app.project_name, esp_app_get_description()->project_name,
                sizeof(app.project_name)) != 0)
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST,
                                   "This is the firmware of another project");

    err = esp_ota_set_boot_partition(partition);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to select the new firmware: %s", esp_err_to_name(err));
        return httpd_resp_send_500(req);
    }

    return send_and_restart(req, "Firmware installed, restarting");
}

static void confirm_firmware(void *arg)
{
    esp_err_t err = esp_ota_mark_app_valid_cancel_rollback();
    if (err == ESP_OK)
        ESP_LOGI(TAG, "New firmware confirmed");
    else
        ESP_LOGE(TAG, "Failed to confirm the new firmware: %s", esp_err_to_name(err));
}

/* After an update, the bootloader goes back to the previous firmware at the next reset, unless the
 * new one is confirmed: done if it still runs after a while, as it can then be updated again. */
static void confirm_firmware_later(void)
{
    esp_ota_img_states_t state;
    if (esp_ota_get_state_partition(esp_ota_get_running_partition(), &state) != ESP_OK ||
        state != ESP_OTA_IMG_PENDING_VERIFY)
        return;

    const esp_timer_create_args_t args = {.callback = confirm_firmware, .name = "confirm"};
    esp_timer_handle_t timer;
    ESP_ERROR_CHECK(esp_timer_create(&args, &timer));
    ESP_ERROR_CHECK(esp_timer_start_once(timer, CONFIRM_DELAY_US));
}

/* Handles all the requests: the function for this one is in user_ctx */
static esp_err_t handle_request(httpd_req_t *req)
{
    esp_err_t (*handler)(httpd_req_t *) = req->user_ctx;

    return check_login(req) ? handler(req) : ESP_OK;
}

#define HANDLER(path, type, function)                                                              \
    {.uri = path, .method = type, .handler = handle_request, .user_ctx = function}

void web_start(void)
{
    static const httpd_uri_t HANDLERS[] = {
        HANDLER("/", HTTP_GET, get_page),
        HANDLER("/api/status", HTTP_GET, get_status),
        HANDLER("/api/settings", HTTP_GET, get_settings),
        HANDLER("/api/settings", HTTP_POST, post_settings),
        HANDLER("/api/firmware", HTTP_POST, post_firmware),
    };

    init_authorization();

    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.stack_size = 6144;
    config.lru_purge_enable = true;

    httpd_handle_t server;
    esp_err_t err = httpd_start(&server, &config);
    if (err != ESP_OK) {
        /* The sensors are still published */
        ESP_LOGE(TAG, "Failed to start the web server: %s", esp_err_to_name(err));
        return;
    }

    for (size_t i = 0; i < sizeof(HANDLERS) / sizeof(HANDLERS[0]); i++)
        ESP_ERROR_CHECK(httpd_register_uri_handler(server, &HANDLERS[i]));

    confirm_firmware_later();
}
