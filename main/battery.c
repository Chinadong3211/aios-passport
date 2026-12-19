#include "battery.h"
#include <stdbool.h>
#include "bsp/bsp_battery.h"

static volatile bool s_ready;

void battery_init_once(void)
{
    (void)bsp_battery_init();
    s_ready = true;
}

int battery_soc(void)
{
    if (!s_ready) return -1;
    int soc = bsp_battery_soc();
    return (soc >= 0 && soc <= 100) ? soc : -1;
}
