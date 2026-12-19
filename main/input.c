#include "input.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
#include "freertos/task.h"
#include "esp_timer.h"
#include "esp_log.h"
#include <string.h>

static const char *TAG = "input";
static adc_oneshot_unit_handle_t s_adc;
static adc_cali_handle_t s_cali;
static QueueHandle_t s_queue;
static bool s_ready;

#define TH_UP_MAX   150
#define TH_DOWN_MAX 447
#define TH_OK_MAX   1900
#define LONG_US     650000
#define DEBOUNCE_N  3

static int read_mv(void)
{
    if (!s_adc || !s_cali) return -1;
    int sum = 0, n = 0;
    for (int i = 0; i < 3; i++) {
        int raw = 0;
        if (adc_oneshot_read(s_adc, ADC_CHANNEL_0, &raw) == ESP_OK) { sum += raw; n++; }
    }
    if (!n) return -1;
    int mv = -1;
    if (adc_cali_raw_to_voltage(s_cali, sum / n, &mv) != ESP_OK) return -1;
    return mv;
}

static int decode_key(int mv)
{
    if (mv < 0) return -1;
    if (mv < TH_UP_MAX) return 0;          /* UP */
    if (mv < TH_DOWN_MAX) return 1;        /* DOWN */
    if (mv < TH_OK_MAX) return 2;          /* OK */
    return -1;                              /* released */
}

static void input_task(void *arg)
{
    (void)arg;
    int stable = -1, cand = -1, cand_n = 0;
    int64_t press_us = 0;
    bool long_sent = false;
    for (;;) {
        int key = decode_key(read_mv());
        if (key == cand) {
            if (cand_n < 1000) cand_n++;
        } else {
            cand = key;
            cand_n = 1;
        }
        int new_stable = stable;
        if (cand_n >= DEBOUNCE_N) new_stable = cand;
        if (new_stable != stable) {
            int old = stable;
            stable = new_stable;
            if (stable >= 0) {
                press_us = esp_timer_get_time();
                long_sent = false;
            } else if (old >= 0) {
                if (!long_sent) {
                    input_event_t ev = old == 0 ? INPUT_UP : (old == 1 ? INPUT_DOWN : INPUT_OK);
                    xQueueSend(s_queue, &ev, 0);
                }
            }
        }
        if (stable >= 0 && !long_sent && (esp_timer_get_time() - press_us) >= LONG_US) {
            if (stable == 0) {
                input_event_t ev = INPUT_UP_LONG;
                xQueueSend(s_queue, &ev, 0);
                long_sent = true;
            } else if (stable == 1) {
                input_event_t ev = INPUT_DOWN_LONG;
                xQueueSend(s_queue, &ev, 0);
                long_sent = true;
            } else if (stable == 2) {
                input_event_t ev = INPUT_OK_LONG;
                xQueueSend(s_queue, &ev, 0);
                long_sent = true;
            }
        }
        vTaskDelay(pdMS_TO_TICKS(15));
    }
}

esp_err_t input_start(void)
{
    if (s_ready) return ESP_OK;
    s_queue = xQueueCreate(16, sizeof(input_event_t));
    if (!s_queue) return ESP_ERR_NO_MEM;
    const adc_oneshot_unit_init_cfg_t ucfg = { .unit_id = ADC_UNIT_1 };
    esp_err_t err = adc_oneshot_new_unit(&ucfg, &s_adc);
    if (err != ESP_OK) { ESP_LOGW(TAG, "ADC unit failed: %s", esp_err_to_name(err)); s_adc = NULL; return err; }
    const adc_oneshot_chan_cfg_t chan = { .atten = ADC_ATTEN_DB_12, .bitwidth = ADC_BITWIDTH_DEFAULT };
    err = adc_oneshot_config_channel(s_adc, ADC_CHANNEL_0, &chan);
    if (err != ESP_OK) { ESP_LOGW(TAG, "ADC channel failed: %s", esp_err_to_name(err)); return err; }
    const adc_cali_curve_fitting_config_t cal = {
        .unit_id = ADC_UNIT_1, .chan = ADC_CHANNEL_0, .atten = ADC_ATTEN_DB_12,
        .bitwidth = ADC_BITWIDTH_DEFAULT,
    };
    err = adc_cali_create_scheme_curve_fitting(&cal, &s_cali);
    if (err != ESP_OK) { ESP_LOGW(TAG, "ADC calibration failed: %s", esp_err_to_name(err)); return err; }
    s_ready = true;
    xTaskCreate(input_task, "input", 3072, NULL, 6, NULL);
    ESP_LOGI(TAG, "ADC buttons ready on GPIO0");
    return ESP_OK;
}

QueueHandle_t input_queue(void) { return s_queue; }
void input_post(input_event_t ev) { if (s_queue) xQueueSend(s_queue, &ev, 0); }
