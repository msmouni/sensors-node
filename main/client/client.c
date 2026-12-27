#include "data.h"
#include "esp_log.h"
#include "mqtt.h"
#include "settings.h"
#include "wifi.h"
#include <arpa/inet.h>
#include <sys/socket.h>

#include "ssd1306.h"

extern ssd1306_t oled;

static const char *TAG = "sensors client";

void tcp_client_task(void *arg)
{
    while (1) {
        ESP_LOGI(TAG, "Connecting to TCP server...");

        int sock = socket(AF_INET, SOCK_STREAM, IPPROTO_IP);

        if (sock < 0) {
            vTaskDelay(pdMS_TO_TICKS(5000));
            continue;
        }

        struct sockaddr_in dest = {
            .sin_addr.s_addr = inet_addr(CONFIG_HOST_IP_ADDR),
            .sin_family = AF_INET,
            .sin_port = htons(CONFIG_HOST_PORT),
        };

        if (connect(sock, (struct sockaddr *)&dest, sizeof(dest)) != 0) {
            ESP_LOGE(TAG, "Failed to connect to server");

            close(sock);
            vTaskDelay(pdMS_TO_TICKS(5000));
            continue;
        }

        ESP_LOGI(TAG, "Connected to server");

        while (1) {
            sensor_data_t sensor_data;
            sensors_data_get(&sensor_data);

            char msg[128];

            snprintf(msg, sizeof(msg),
                     "htu_temp=%.2f htu_hum=%.2f bmp_temp=%.2f bmp_pressure=%.2f\n",
                     sensor_data.htu_temperature.value, sensor_data.htu_humidity.value,
                     sensor_data.bmp_temperature, sensor_data.bmp_pressure);

            int ret = send(sock, msg, strlen(msg), 0);

            if (ret < 0) {
                ESP_LOGE(TAG, "Failed to send message");
                break;
            }

            vTaskDelay(pdMS_TO_TICKS(CONFIG_SENSOR_PUBLISH_PERIOD_MS));
        }
    }
}

void mqtt_client_task(void *arg)
{
    while (mqtt_app_start() != 0) {
        if (!wifi_is_setup_open())
            ssd1306_draw_line(&oled, 1, "MQTT start failed");

        ESP_LOGE(TAG, "Failed to start MQTT client");
        vTaskDelay(pdMS_TO_TICKS(5000));
    }

    const TickType_t period = pdMS_TO_TICKS(1000) * settings_get()->publish_period_s;
    const char *shown = NULL;
    bool was_connected = false;
    bool published = false;
    TickType_t last_publish = 0;

    while (1) {
        bool connected = mqtt_is_connected();

        was_connected |= connected;
        const char *status = connected       ? "MQTT connected"
                             : was_connected ? "MQTT disconnected"
                                             : "MQTT connecting...";

        /* Drawn again after the setup network is closed */
        if (wifi_is_setup_open()) {
            shown = NULL;
        } else if (status != shown) {
            ssd1306_draw_line(&oled, 1, status);
            shown = status;
        }

        /* A failed publish is retried on the next iteration, not after a whole period */
        if (connected && (!published || xTaskGetTickCount() - last_publish >= period)) {
            sensor_data_t sensor_data;
            sensors_data_get(&sensor_data);

            if (mqtt_publish_sensor(&sensor_data) >= 0) {
                published = true;
                last_publish = xTaskGetTickCount();
            }
        }

        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}
