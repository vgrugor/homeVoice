// Останнє Відключення в NVS (простір «power»), щоб пережити перезавантаження: тоді пристрій знає,
// відколи немає Мережі, і не повторює Повідомлення.
#pragma once

#include <stdbool.h>

#include "power.h"

// Записати поверх попереднього. false — не вдалося.
bool power_store_save(const power_record_t *r);

// false — запису немає або він пошкоджений.
bool power_store_load(power_record_t *out);
