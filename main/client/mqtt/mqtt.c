#include "mqtt.h"

#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_system.h"
#include "mqtt_client.h"
#include "settings.h"

static const char *TAG = "mqtt";

extern const uint8_t ca_cert_start[] asm("_binary_ca_crt_start");
extern const uint8_t ca_cert_end[] asm("_binary_ca_crt_end");

static esp_mqtt_client_handle_t client;
static volatile bool mqtt_connected = false;

static void mqtt_event_handler(void *handler_args, esp_event_base_t base, int32_t event_id,
                               void *event_data)
{
    ESP_LOGD(TAG, "Event dispatched from event loop base=%s, event_id=%" PRIi32, base, event_id);
    esp_mqtt_event_handle_t event = event_data;

    switch ((esp_mqtt_event_id_t)event_id) {
    case MQTT_EVENT_CONNECTED:
        ESP_LOGI(TAG, "MQTT_EVENT_CONNECTED");
        mqtt_connected = true;
        break;
    case MQTT_EVENT_DISCONNECTED:
        ESP_LOGI(TAG, "MQTT_EVENT_DISCONNECTED");
        mqtt_connected = false;
        break;
    case MQTT_EVENT_PUBLISHED:
        ESP_LOGI(TAG, "MQTT_EVENT_PUBLISHED, msg_id=%d", event->msg_id);
        break;
    case MQTT_EVENT_ERROR:
        /* A lost connection is also reported by MQTT_EVENT_DISCONNECTED */
        ESP_LOGE(TAG, "MQTT_EVENT_ERROR");

        if (event->error_handle->error_type == MQTT_ERROR_TYPE_TCP_TRANSPORT) {
            ESP_LOGE(TAG, "Last error code reported from esp-tls: 0x%x",
                     event->error_handle->esp_tls_last_esp_err);
            ESP_LOGE(TAG, "Last tls stack error number: 0x%x",
                     event->error_handle->esp_tls_stack_err);
            ESP_LOGE(TAG, "Last captured errno : %d (%s)",
                     event->error_handle->esp_transport_sock_errno,
                     strerror(event->error_handle->esp_transport_sock_errno));
        } else if (event->error_handle->error_type == MQTT_ERROR_TYPE_CONNECTION_REFUSED) {
            ESP_LOGE(TAG, "Connection refused error: 0x%x",
                     event->error_handle->connect_return_code);
        } else {
            ESP_LOGE(TAG, "Unknown error type: 0x%x", event->error_handle->error_type);
        }
        break;
    default:
        ESP_LOGI(TAG, "Other event id:%d", event->event_id);
        break;
    }
}

bool mqtt_is_connected(void) { return mqtt_connected; }

int mqtt_app_start(void)
{
    const settings_t *settings = settings_get();

    esp_mqtt_client_config_t cfg = {
        .broker.address.hostname = settings->mqtt_host,
        .broker.address.port = settings->mqtt_port,
        .broker.address.transport = MQTT_TRANSPORT_OVER_TCP,
    };

    if (settings->mqtt_user[0]) {
        cfg.credentials.username = settings->mqtt_user;
        cfg.credentials.authentication.password = settings->mqtt_password;
    }

    ESP_LOGI(TAG, "Broker: %s:%u", settings->mqtt_host, settings->mqtt_port);

    ESP_LOGI(TAG, "[APP] Free memory: %" PRIu32 " bytes", esp_get_free_heap_size());
    client = esp_mqtt_client_init(&cfg);
    if (client == NULL)
        return -1;

    esp_mqtt_client_register_event(client, ESP_EVENT_ANY_ID, mqtt_event_handler, NULL);

    /* The client connects, and reconnects, in the background */
    if (esp_mqtt_client_start(client) != ESP_OK) {
        esp_mqtt_client_destroy(client);
        client = NULL;
        return -1;
    }

    return 0;
}

int mqtt_publish_sensor(const sensor_data_t *data)
{
    if (!mqtt_connected || client == NULL)
        return -1;

    /* Failed measurements are left out of the payload */
    char payload[128] = "";
    size_t len = 0;

    if (data->htu_temperature.is_valid)
        len += snprintf(payload + len, sizeof(payload) - len, ",\"htu_temp\":%.2f",
                        data->htu_temperature.value);
    if (data->htu_humidity.is_valid)
        len += snprintf(payload + len, sizeof(payload) - len, ",\"htu_hum\":%.2f",
                        data->htu_humidity.value);
    if (data->bmp_is_valid)
        len +=
            snprintf(payload + len, sizeof(payload) - len, ",\"bmp_temp\":%.2f,\"bmp_press\":%.2f",
                     data->bmp_temperature, data->bmp_pressure);

    /* No valid measurement, or not enough room for the closing brace */
    if (len == 0 || len + 1 >= sizeof(payload))
        return -1;

    payload[0] = '{'; /* replaces the first comma */
    payload[len] = '}';
    payload[len + 1] = '\0';

    /* (topic, payload, len, qos, retain) */
    int msg_id = esp_mqtt_client_publish(client, settings_get()->mqtt_topic, payload, 0, 1, 1);

    if (msg_id < 0) {
        ESP_LOGW(TAG, "Publish failed");
        return -1;
    }

    return msg_id;
}
