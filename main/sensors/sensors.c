#include "sensors.h"
#include "bmp280.h"
#include "data.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "htu21d.h"
#include "osal/i2c.h"
#include "wifi.h"

static const char *TAG = "sensor_app";

static htu21d_t htu;
static esp_i2c_t htu_i2c;

static bmp280_t bmp;
static esp_i2c_t bmp_i2c;
static bool bmp_ready = false; // calibration read and sensor configured

static sensor_data_t g_sensor_data;

//////////////////////////////// TMP: MOve
#include "ssd1306.h"

#include "esp_netif.h"
#include "esp_wifi.h"

ssd1306_t oled;

////////////////////////////

int sensor_htu_init(i2c_master_bus_handle_t bus)
{
    i2c_device_config_t htu_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = HTU21D_I2C_ADDR,
        .scl_speed_hz = 100000,
    };

    ESP_ERROR_CHECK(i2c_master_bus_add_device(bus, &htu_cfg, &htu_i2c.dev));

    htu_i2c.osal.ctx = &htu_i2c;
    htu_i2c.osal.write = esp_i2c_write;
    htu_i2c.osal.read = esp_i2c_read;
    htu_i2c.osal.write_read = esp_i2c_write_read;
    htu_i2c.osal.delay_ms = esp_i2c_delay_ms;

    return htu21d_init(&htu, &htu_i2c.osal);
}

static int sensor_bmp_init(i2c_master_bus_handle_t bus)
{
    i2c_device_config_t bmp_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = BMP280_I2C_ADDR,
        .scl_speed_hz = 100000,
    };

    ESP_ERROR_CHECK(i2c_master_bus_add_device(bus, &bmp_cfg, &bmp_i2c.dev));

    bmp_i2c.osal.ctx = &bmp_i2c;
    bmp_i2c.osal.write = esp_i2c_write;
    bmp_i2c.osal.read = esp_i2c_read;
    bmp_i2c.osal.write_read = esp_i2c_write_read;
    bmp_i2c.osal.delay_ms = esp_i2c_delay_ms;

    int ret = bmp280_init(&bmp, &bmp_i2c.osal);
    bmp_ready = ret == 0;

    return ret;
}

void sensors_init(i2c_master_bus_handle_t bus)
{
    // HTU21D
    if (sensor_htu_init(bus))
        ESP_LOGE(TAG, "Failed to initialize HTU21D sensor");

    // BMP280
    if (sensor_bmp_init(bus))
        ESP_LOGE(TAG, "Failed to initialize BMP280 sensor");

    // TODO: MOVE
    ssd1306_create(&oled, bus);

    ssd1306_init(&oled);
}

static void sensor_app_update(void)
{
    g_sensor_data.htu_temperature = htu21d_read_temperature_no_hold(&htu);
    g_sensor_data.htu_humidity = htu21d_read_humidity_no_hold(&htu);

    // Measurements are meaningless without the calibration data read at initialization
    if (!bmp_ready)
        bmp_ready = bmp280_init(&bmp, &bmp_i2c.osal) == 0;

    // The driver also reports a pressure of 0 when it cannot be computed
    g_sensor_data.bmp_is_valid = bmp_ready &&
                                 bmp280_get_measurement(&bmp, &g_sensor_data.bmp_temperature,
                                                        &g_sensor_data.bmp_pressure) == 0 &&
                                 g_sensor_data.bmp_pressure > 0;

    if (!g_sensor_data.htu_temperature.is_valid || !g_sensor_data.htu_humidity.is_valid)
        ESP_LOGW(TAG, "Failed to read HTU21D sensor");
    if (!g_sensor_data.bmp_is_valid)
        ESP_LOGW(TAG, "Failed to read BMP280 sensor");

    sensors_data_set(&g_sensor_data);

    ESP_LOGD(TAG, "HTU21D: T=%.2fC H=%.2f%%", g_sensor_data.htu_temperature.value,
             g_sensor_data.htu_humidity.value);

    ESP_LOGD(TAG, "BMP280: T=%.2fC P=%.2fhPa\n", g_sensor_data.bmp_temperature,
             g_sensor_data.bmp_pressure);

    /////////////////////// TODO: Move
    if (wifi_is_setup_open())
        return;

    char line0[22];
    char line2[22];
    char line3[22];

    esp_netif_ip_info_t ip;
    esp_netif_get_ip_info(esp_netif_get_handle_from_ifkey("WIFI_STA_DEF"), &ip);

    char ip_string[16];

    snprintf(ip_string, sizeof(ip_string), IPSTR, IP2STR(&ip.ip));

    snprintf(line0, sizeof(line0), "IP:%s",
             ip_string // e.g. "192.168.1.42"
    );

    snprintf(line2, sizeof(line2), "H:%.1f%% T:%.1fC", g_sensor_data.htu_humidity.value,
             g_sensor_data.htu_temperature.value);

    snprintf(line3, sizeof(line3), "P:%.0fhPa T:%.1f", g_sensor_data.bmp_pressure,
             g_sensor_data.bmp_temperature);

    if (!g_sensor_data.htu_temperature.is_valid || !g_sensor_data.htu_humidity.is_valid)
        snprintf(line2, sizeof(line2), "HTU21D error");
    if (!g_sensor_data.bmp_is_valid)
        snprintf(line3, sizeof(line3), "BMP280 error");

    ssd1306_draw_line(&oled, 0, line0);
    ssd1306_draw_line(&oled, 2, line2);
    ssd1306_draw_line(&oled, 3, line3);
}

void sensor_task(void *arg)
{
    while (1) {
        sensor_app_update();

        vTaskDelay(pdMS_TO_TICKS(CONFIG_SENSOR_READ_PERIOD_MS));
    }
}