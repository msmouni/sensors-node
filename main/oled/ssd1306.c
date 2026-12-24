#include "ssd1306.h"
#include "fonts/5x8_vertikal_LSB_1.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#include <string.h>

#define SSD1306_I2C_CMD 0x00
#define SSD1306_I2C_DATA 0x40

/* Lines are drawn from several tasks */
static SemaphoreHandle_t draw_mutex;

static esp_err_t ssd1306_write_byte(ssd1306_t *disp, uint8_t control, uint8_t value)
{
    uint8_t buf[2] = {control, value};

    return i2c_master_transmit(disp->dev, buf, sizeof(buf), -1);
}

static inline esp_err_t ssd1306_cmd(ssd1306_t *disp, uint8_t cmd)
{
    return ssd1306_write_byte(disp, SSD1306_I2C_CMD, cmd);
}

static inline esp_err_t ssd1306_data(ssd1306_t *disp, uint8_t data)
{
    return ssd1306_write_byte(disp, SSD1306_I2C_DATA, data);
}

esp_err_t ssd1306_create(ssd1306_t *disp, i2c_master_bus_handle_t bus)
{
    draw_mutex = xSemaphoreCreateMutex();

    i2c_device_config_t cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = SSD1306_I2C_ADDR,
        .scl_speed_hz = 400000,
    };

    return i2c_master_bus_add_device(bus, &cfg, &disp->dev);
}

esp_err_t ssd1306_init(ssd1306_t *disp)
{
    ssd1306_cmd(disp, 0xAE);

    ssd1306_cmd(disp, 0xD5);
    ssd1306_cmd(disp, 0x80);

    ssd1306_cmd(disp, 0xA8);
    ssd1306_cmd(disp, 0x1F);

    ssd1306_cmd(disp, 0xD3);
    ssd1306_cmd(disp, 0x00);

    ssd1306_cmd(disp, 0x40);

    ssd1306_cmd(disp, 0x8D);
    ssd1306_cmd(disp, 0x14);

    ssd1306_cmd(disp, 0x20);
    ssd1306_cmd(disp, 0x00);

    ssd1306_cmd(disp, 0xA1);

    ssd1306_cmd(disp, 0xC8);

    ssd1306_cmd(disp, 0xDA);
    ssd1306_cmd(disp, 0x02);

    ssd1306_cmd(disp, 0x81);
    ssd1306_cmd(disp, 0x7F);

    ssd1306_cmd(disp, 0xA4);
    ssd1306_cmd(disp, 0xA6);

    ssd1306_clear(disp);

    ssd1306_cmd(disp, 0xAF);

    return ESP_OK;
}

void ssd1306_set_cursor(ssd1306_t *disp, uint8_t page, uint8_t column)
{
    ssd1306_cmd(disp, 0xB0 | (page & 0x07));

    ssd1306_cmd(disp, 0x00 | (column & 0x0F));

    ssd1306_cmd(disp, 0x10 | (column >> 4));
}

void ssd1306_clear(ssd1306_t *disp)
{
    for (int page = 0; page < 4; page++) {

        ssd1306_set_cursor(disp, page, 0);

        for (int i = 0; i < 128; i++) {
            ssd1306_data(disp, 0x00);
        }
    }
}

void ssd1306_draw_char(ssd1306_t *disp, char c)
{
    const uint8_t *glyph = (const uint8_t *)font[(uint8_t)c];

    for (int i = 0; i < 5; i++) {

        ssd1306_data(disp, glyph[i]);
    }

    ssd1306_data(disp, 0x00);
}

void ssd1306_draw_string(ssd1306_t *disp, uint8_t page, uint8_t col, const char *str)
{
    ssd1306_set_cursor(disp, page, col);

    while (*str) {

        ssd1306_draw_char(disp, *str++);
    }
}

void ssd1306_draw_line(ssd1306_t *disp, uint8_t page, const char *str)
{
    xSemaphoreTake(draw_mutex, portMAX_DELAY);

    ssd1306_set_cursor(disp, page, 0);

    int len = strlen(str);

    for (int i = 0; i < SSD1306_CHARS_PER_LINE; i++) {
        if (i < len)
            ssd1306_draw_char(disp, str[i]);
        else
            ssd1306_draw_char(disp, ' ');
    }

    xSemaphoreGive(draw_mutex);
}

void ssd1306_clear_line(ssd1306_t *disp, uint8_t page)
{
    ssd1306_set_cursor(disp, page, 0);

    for (int i = 0; i < SSD1306_WIDTH; i++) {
        ssd1306_data(disp, 0x00);
    }
}

void ssd1306_destroy(ssd1306_t *disp)
{
    if (disp->dev) {
        i2c_master_bus_rm_device(disp->dev);
    }
}