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

static const char *reset_reason_name(esp_reset_reason_t r)
{
    switch (r) {
    case ESP_RST_POWERON: return "poweron";
    case ESP_RST_SW: return "sw";
    case ESP_RST_PANIC: return "panic";
    case ESP_RST_INT_WDT: return "int_wdt";
    case ESP_RST_TASK_WDT: return "task_wdt";
    case ESP_RST_WDT: return "wdt";
    case ESP_RST_DEEPSLEEP: return "deepsleep";
    case ESP_RST_BROWNOUT: return "brownout";
    case ESP_RST_SDIO: return "sdio";
    default: return "other";
    }
}

static void boot_record(void)
{
    uint8_t cnt = (uint8_t)(cfg_get_u8("boot_count", 0) + 1);
    if (cnt == 0) cnt = 1;
    cfg_set_u8("boot_count", cnt);
    char line[180];
    esp_reset_reason_t rr = esp_reset_reason();
    snprintf(line, sizeof(line), "boot #%u reset=%s heap=%u largest=%u\n",
             (unsigned)cnt, reset_reason_name(rr),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_8BIT),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
    long sz = files_size("/system/boot.log");
    if (sz > 4096) files_write_all("/system/boot.log", "", 0, false);
    files_write_all("/system/boot.log", line, strlen(line), true);
    aios_log("boot #%u reset=%s", (unsigned)cnt, reset_reason_name(rr));
}

static void wdt_task(void *arg)
{
    (void)arg;
    uint32_t last = ui_heartbeat_count();
    unsigned stalled = 0;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(1000));
        uint32_t now = ui_heartbeat_count();
        if (now == last) {
            if (++stalled >= 30) {
                aios_log("watchdog: UI heartbeat stalled 30s; restarting");
                cfg_set_u8("last_watchdog", 1);
                vTaskDelay(pdMS_TO_TICKS(50));
                esp_restart();
            }
        } else {
            stalled = 0;
            last = now;
        }
    }
}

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
    printf("\nAIOS Passport 1.1.1 booting\n");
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
        boot_record();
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
    xTaskCreate(wdt_task, "wdt", 2048, NULL, 1, NULL);
    xTaskCreate(net_task, "net", 8192, NULL, 3, NULL);
    aios_log("AIOS Passport 1.1.1 started");
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(10000));
        aios_log("heap free=%u largest=%u", (unsigned)heap_caps_get_free_size(MALLOC_CAP_8BIT),
                 (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
    }
}
