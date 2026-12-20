#include "display.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_vendor.h"
#include "driver/spi_master.h"
#include "driver/gpio.h"
#include "driver/ledc.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "esp_log.h"

static const char *TAG = "display";
static esp_lcd_panel_handle_t s_panel;
static esp_lcd_panel_io_handle_t s_io;
static SemaphoreHandle_t s_buf_free;
static uint8_t s_backlight_pct = 100;

#define LCD_CS   1
#define LCD_SCLK 8
#define LCD_MOSI 9
#define LCD_DC   20
#define LCD_BL   21
static const gpio_num_t s_lcd_pins[] = { LCD_CS, LCD_SCLK, LCD_MOSI, LCD_DC, LCD_BL };
static const uint8_t s_lcd_safe[] = { 1, 0, 0, 0, 0 };

static void display_release_deep_sleep_holds(void)
{
    gpio_deep_sleep_hold_dis();
    for (size_t i = 0; i < sizeof(s_lcd_pins) / sizeof(s_lcd_pins[0]); i++) {
        gpio_config_t cfg = {
            .pin_bit_mask = 1ULL << (unsigned)s_lcd_pins[i],
            .mode = GPIO_MODE_OUTPUT, .pull_up_en = GPIO_PULLUP_DISABLE,
            .pull_down_en = GPIO_PULLDOWN_DISABLE, .intr_type = GPIO_INTR_DISABLE,
        };
        gpio_config(&cfg);
        gpio_set_level(s_lcd_pins[i], s_lcd_safe[i]);
    }
    for (size_t i = 0; i < sizeof(s_lcd_pins) / sizeof(s_lcd_pins[0]); i++) gpio_hold_dis(s_lcd_pins[i]);
}

static bool IRAM_ATTR on_color_done(esp_lcd_panel_io_handle_t io,
                                    esp_lcd_panel_io_event_data_t *edata, void *user_ctx)
{
    BaseType_t woken = pdFALSE;
    if (s_buf_free) xSemaphoreGiveFromISR(s_buf_free, &woken);
    return woken == pdTRUE;
}

static void backlight_init(void)
{
    ledc_timer_config_t t = {
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .timer_num = LEDC_TIMER_0,
        .duty_resolution = LEDC_TIMER_10_BIT,
        .freq_hz = 5000,
        .clk_cfg = LEDC_AUTO_CLK,
    };
    ESP_ERROR_CHECK(ledc_timer_config(&t));
    ledc_channel_config_t ch = {
        .gpio_num = LCD_BL,
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .channel = LEDC_CHANNEL_0,
        .timer_sel = LEDC_TIMER_0,
        .duty = 0,
        .hpoint = 0,
    };
    ESP_ERROR_CHECK(ledc_channel_config(&ch));
    ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, 1023);
    ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0);
    s_backlight_pct = 100;
}

void display_set_backlight(uint8_t percent)
{
    if (percent > 100) percent = 100;
    s_backlight_pct = percent;
    uint32_t duty = (1023u * percent) / 100u;
    ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, duty);
    ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0);
}

uint8_t display_get_backlight(void) { return s_backlight_pct; }

esp_err_t display_init(void)
{
    display_release_deep_sleep_holds();
    s_buf_free = xSemaphoreCreateCounting(2, 2);
    if (!s_buf_free) return ESP_ERR_NO_MEM;

    spi_bus_config_t bus = {
        .mosi_io_num = LCD_MOSI,
        .sclk_io_num = LCD_SCLK,
        .miso_io_num = -1,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = AIOS_W * 64 * 2,
    };
    ESP_ERROR_CHECK(spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO));

    esp_lcd_panel_io_spi_config_t io_cfg = {
        .cs_gpio_num = LCD_CS,
        .dc_gpio_num = LCD_DC,
        .pclk_hz = 80 * 1000 * 1000,
        .spi_mode = 0,
        .lcd_cmd_bits = 8,
        .lcd_param_bits = 8,
        .trans_queue_depth = 4,
    };
    ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)SPI2_HOST, &io_cfg, &s_io));
    esp_lcd_panel_io_callbacks_t cbs = {
        .on_color_trans_done = on_color_done,
    };
    ESP_ERROR_CHECK(esp_lcd_panel_io_register_event_callbacks(s_io, &cbs, NULL));

    esp_lcd_panel_dev_config_t dev = {
        .reset_gpio_num = -1,
        .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB,
        .bits_per_pixel = 16,
    };
    ESP_ERROR_CHECK(esp_lcd_new_panel_st7789(s_io, &dev, &s_panel));
    ESP_ERROR_CHECK(esp_lcd_panel_reset(s_panel));
    ESP_ERROR_CHECK(esp_lcd_panel_init(s_panel));

    static const struct { uint8_t cmd; uint8_t len; uint8_t data[16]; uint8_t delay_ms; } cmds[] = {
        {0xB2, 5, {0x05,0x05,0x00,0x33,0x33}, 0},
        {0xB7, 1, {0x35}, 0},
        {0xBB, 1, {0x21}, 0},
        {0xC0, 1, {0x2C}, 0},
        {0xC2, 1, {0x01}, 0},
        {0xC3, 1, {0x0B}, 0},
        {0xC4, 1, {0x20}, 0},
        {0xC6, 1, {0x0F}, 0},
        {0xD0, 2, {0xA7,0xA1}, 0},
        {0xD0, 2, {0xA4,0xA1}, 0},
        {0xD6, 1, {0xA1}, 0},
        {0xE0, 14, {0xD0,0x04,0x08,0x0A,0x09,0x05,0x2D,0x43,0x49,0x09,0x16,0x15,0x26,0x2B}, 0},
        {0xE1, 14, {0xD0,0x03,0x09,0x0A,0x0A,0x06,0x2E,0x44,0x40,0x3A,0x15,0x15,0x26,0x2A}, 10},
    };
    for (size_t i = 0; i < sizeof(cmds)/sizeof(cmds[0]); i++) {
        ESP_ERROR_CHECK(esp_lcd_panel_io_tx_param(s_io, cmds[i].cmd, cmds[i].data, cmds[i].len));
        if (cmds[i].delay_ms) vTaskDelay(pdMS_TO_TICKS(cmds[i].delay_ms));
    }
    ESP_ERROR_CHECK(esp_lcd_panel_invert_color(s_panel, true));
    ESP_ERROR_CHECK(esp_lcd_panel_mirror(s_panel, false, false));
    ESP_ERROR_CHECK(esp_lcd_panel_set_gap(s_panel, 0, 0));
    ESP_ERROR_CHECK(esp_lcd_panel_disp_on_off(s_panel, true));
    backlight_init();
    ESP_LOGI(TAG, "ST7789P3 240x320 ready");
    return ESP_OK;
}

void display_acquire_buffer(void)
{
    if (s_buf_free) xSemaphoreTake(s_buf_free, portMAX_DELAY);
}

void display_wait_idle(void)
{
    if (s_buf_free) {
        xSemaphoreTake(s_buf_free, portMAX_DELAY);
        xSemaphoreTake(s_buf_free, portMAX_DELAY);
        xSemaphoreGive(s_buf_free);
        xSemaphoreGive(s_buf_free);
    }
}

esp_err_t display_submit_async(int y0, int height, const void *pixels)
{
    if (!s_panel || y0 < 0 || height <= 0 || y0 + height > AIOS_H) return ESP_ERR_INVALID_ARG;
    esp_err_t err = esp_lcd_panel_draw_bitmap(s_panel, 0, y0, AIOS_W, y0 + height, pixels);
    if (err != ESP_OK && s_buf_free) xSemaphoreGive(s_buf_free);
    return err;
}
