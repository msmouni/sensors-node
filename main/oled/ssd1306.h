#pragma once

#include "driver/i2c_master.h"
#include "esp_err.h"

#include <stdint.h>

#define SSD1306_I2C_ADDR 0x3C

#define SSD1306_WIDTH 128
#define SSD1306_HEIGHT 32

#define SSD1306_CHAR_WIDTH 5
#define SSD1306_SPACING 1

#define SSD1306_CHARS_PER_LINE (SSD1306_WIDTH / (SSD1306_CHAR_WIDTH + SSD1306_SPACING))

typedef struct {
    i2c_master_dev_handle_t dev;
} ssd1306_t;

esp_err_t ssd1306_create(ssd1306_t *disp, i2c_master_bus_handle_t bus);

esp_err_t ssd1306_init(ssd1306_t *disp);

void ssd1306_clear(ssd1306_t *disp);

void ssd1306_set_cursor(ssd1306_t *disp, uint8_t page, uint8_t column);

void ssd1306_draw_char(ssd1306_t *disp, char c);

void ssd1306_draw_string(ssd1306_t *disp, uint8_t page, uint8_t col, const char *str);

void ssd1306_draw_line(ssd1306_t *disp, uint8_t page, const char *str);

void ssd1306_clear_line(ssd1306_t *disp, uint8_t page);

void ssd1306_destroy(ssd1306_t *disp);