#pragma once
// Initialize the CW2017 once (called from the network task) and read the
// cached-free SOC on demand. The UI polls it every few seconds.
void battery_init_once(void);
int battery_soc(void);
