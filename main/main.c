#include "config.h"
#include "files.h"
#include "shell.h"
#include "display.h"
#include "input.h"
#include "web.h"
#include "ui.h"
#include "deepseek.h"
#include "battery.h"
#include "bsp/bsp_audio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_heap_caps.h"
#include <stdio.h>
#include <string.h>

static const char *TAG = "aios";

static void net_task(void *arg)
{
    (void)arg;
    esp_err_t err = net_start();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "net_start failed: %s", esp_err_to_name(err));
        aios_log("net_start failed: %s", esp_err_to_name(err));
        battery_init_once();
        vTaskDelete(NULL);
        return;
    }
    err = web_start();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "web_start failed: %s", esp_err_to_name(err));
        aios_log("web_start failed: %s", esp_err_to_name(err));
    } else {
        aios_log("web UI ready on http://%s/", "192.168.4.1");
        ESP_LOGI(TAG, "heap after web: free=%u largest=%u", (unsigned)heap_caps_get_free_size(MALLOC_CAP_8BIT), (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
    }
    battery_init_once();
    vTaskDelete(NULL);
}

void app_main(void)
{
    printf("\nAIOS Passport 1.0 booting\n");
    cfg_init();
    bsp_audio_set_volume(cfg_get_u8("volume", 70));
    esp_err_t err = files_init();
    if (err == ESP_OK) {
        files_mkdir_p("/scripts");
        files_mkdir_p("/packages");
        files_mkdir_p("/wallpapers");
        files_mkdir_p("/notes");
        files_mkdir_p("/apps");
        files_mkdir_p("/system");
    } else {
        ESP_LOGE(TAG, "storage mount failed: %s", esp_err_to_name(err));
    }
    shell_init();
    ds_init();
    ESP_ERROR_CHECK(display_init());
    display_set_backlight(cfg_get_u8("brightness", 100));
    err = input_start();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "buttons unavailable: %s", esp_err_to_name(err));
        aios_log("buttons unavailable: %s", esp_err_to_name(err));
    }
    ui_start();
    xTaskCreate(net_task, "net", 8192, NULL, 3, NULL);
    aios_log("AIOS Passport 1.0 started");
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(10000));
        aios_log("heap free=%u largest=%u", (unsigned)heap_caps_get_free_size(MALLOC_CAP_8BIT),
                 (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
    }
}
