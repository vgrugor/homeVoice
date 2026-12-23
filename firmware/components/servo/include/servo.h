// Сервопривід SG90, що нахиляє Голову: GPIO21, імпульси 50 Гц від MCPWM (LEDC зайнята підсвіткою).
#pragma once

#include <stdbool.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

// Імпульсів ще немає: пін низький, привід мовчить.
esp_err_t servo_init(void);

// Кут у десятих градуса від «прямо», вгору — додатні; обрізається до ±20°. Діє з наступного імпульсу.
void servo_set_angle(int tenths);

// Подавати імпульси чи ні. Без них SG90 не тримає кут мотором і не гуде. Останній імпульс
// завжди цілий: обрізаний привід сприйняв би як інший кут.
void servo_set_pulse(bool on);

#ifdef __cplusplus
}
#endif
