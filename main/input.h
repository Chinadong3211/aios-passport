#pragma once
#include <stdbool.h>
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"

typedef enum {
    INPUT_UP = 0,
    INPUT_DOWN,
    INPUT_OK,
    INPUT_OK_LONG,
    INPUT_UP_LONG,
    INPUT_DOWN_LONG,
    INPUT_HOME,
} input_event_t;

esp_err_t input_start(void);
QueueHandle_t input_queue(void);
void input_post(input_event_t ev);
