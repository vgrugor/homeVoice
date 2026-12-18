#pragma once

// Wi-Fi: підключення до мережі з secrets.h і перепідключення після обриву.

#include <stdbool.h>

#include "esp_err.h"
#include "freertos/FreeRTOS.h"

#ifdef __cplusplus
extern "C" {
#endif

// Запустити Wi-Fi. Не чекає підключення: воно відбувається у фоні й повторюється після обриву.
esp_err_t net_start(const char *ssid, const char *password);
// Чи є IP-адреса прямо зараз.
bool net_connected(void);
// Чекати підключення не довше timeout. true — підключено.
bool net_wait_connected(TickType_t timeout);
// Рівень сигналу точки доступу, дБм (0 — не підключено).
int net_rssi(void);

#ifdef __cplusplus
}
#endif
