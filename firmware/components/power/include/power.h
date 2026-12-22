// Мережа й Відключення: чи працює адаптер ДБЖ, межі останнього Відключення й коли сказати про це
// вголос. Чиста логіка без заліза: датчик читає, запис у NVS зберігає, а Повідомлення озвучує
// прокладка.
//
// Два годинники: now — мілісекунди від будь-якої точки відліку (модуль лише порівнює моменти),
// wall — час UNIX у секундах, 0 — ще невідомий.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define POWER_SAMPLE_MS       100      // як часто викликати power_sample
#define POWER_LOST_MS         3000     // стільки поспіль без напруги — Мережі немає
#define POWER_BACK_MS         3000     // стільки поспіль із напругою — Мережа повернулася
// Реле напруги тримає будинок без струму 30 с навіть після секундного блимання. Відключення —
// лише довше за це, із запасом.
#define POWER_OUTAGE_MS       40000
#define POWER_NOTICE_WAIT_MS  300000   // стільки Повідомлення чекає на спокій або на час

// Останнє Відключення, як його зберігають у NVS. Час UNIX, секунди.
typedef struct {
    int64_t from;      // 0 — запису немає
    int64_t to;        // 0 — ще триває
} power_record_t;

typedef enum {
    POWER_NOTICE_NONE,
    POWER_NOTICE_OFF,  // Мережа зникла
    POWER_NOTICE_ON,   // Мережа повернулася
} power_notice_t;

// Обставини, які знає прокладка.
typedef struct {
    bool level;        // є напруга на вході ДБЖ просто зараз
    bool busy;         // Звернення, відкрита Сесія, Дзвінок або Жарт на рух
    bool quiet;        // Тихі години; має зміст, лише коли час відомий
    int64_t wall;      // 0 — час ще невідомий
} power_input_t;

typedef struct {
    // Результат — читати після power_sample.
    bool mains;              // Мережа є; значок батареї — коли false
    bool outage;             // триває Відключення
    power_record_t record;   // останнє Відключення
    unsigned notice_id;      // номер зміни, про яку Повідомлення; нова зміна — новий номер
    // Внутрішнє.
    bool started;
    bool level;
    uint32_t level_since;
    uint32_t lost_at;        // коли зникла Мережа; після запуску посеред Відключення невідомо
    bool lost_at_known;
    uint32_t from_ms, to_ms; // межі Відключення, які чекають на час
    bool from_pending, to_pending;
    bool told;               // що людина вже знає: true — «світла немає»
    bool waiting;            // Повідомлення чекає
    uint32_t waiting_since;
    bool can_speak;
} power_t;

// saved — запис із NVS або NULL. Незавершений означає, що пристрій перезавантажився посеред
// Відключення: про нього вже сказано.
void power_init(power_t *p, const power_record_t *saved);

// Новий відлік датчика. true — record змінився, його треба зберегти.
bool power_sample(power_t *p, const power_input_t *in, uint32_t now);

// Повідомлення, яке можна сказати просто зараз. Поки прокладка готує звук, пам'ятати notice_id.
power_notice_t power_notice(const power_t *p);

// Звук для зміни id готовий. true — грати негайно, вдруге цього Повідомлення не буде. false —
// поки не можна: якщо notice_id той самий, спробувати пізніше, інакше звук викинути.
// Повідомлення, що не дочекалося спокою, забуто, коли power_notice_waiting — false.
bool power_notice_start(power_t *p, unsigned id);

// Чи Повідомлення ще чекає на свою мить (зокрема поки зайнято).
bool power_notice_waiting(const power_t *p);

// Для функції get_power.
typedef struct {
    bool mains;
    int64_t since;           // без Мережі: відколи; 0 — невідомо
    int64_t seconds;         // без Мережі: скільки вже; -1 — невідомо
    bool has_last;           // є завершене Відключення: його межі — у power_t.record
} power_info_t;

power_info_t power_info(const power_t *p, int64_t wall, uint32_t now);

// Тривалість завершеного Відключення, секунди; -1 — невідома.
int64_t power_last_seconds(const power_t *p);

// Тривалість для моделі, округлена до хвилин: «1 хв», «45 хв», «2 год», «2 год 15 хв».
// out — щонайменше POWER_DURATION_LEN байтів.
#define POWER_DURATION_LEN 48
void power_duration_text(int64_t seconds, char *out, size_t size);

#ifdef __cplusplus
}
#endif
