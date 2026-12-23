#include "servo.h"

#include "driver/mcpwm_prelude.h"
#include "esp_check.h"

static const char *TAG = "servo";

#define SERVO_GPIO          21
#define SERVO_TICK_HZ       1000000   // один такт — 1 мкс
#define SERVO_PERIOD_US     20000     // 50 Гц

// Підібрати на корпусі: 1500 мкс — прямо; якщо Голова йде не в той бік, напрямок −1.
#define SERVO_CENTER_US     1500
#define SERVO_DIRECTION     1
#define SERVO_US_PER_10_DEG 105       // ~10,5 мкс на градус
#define SERVO_LIMIT         200       // ±20°: далі — упори корпусу

static mcpwm_timer_handle_t timer;
static mcpwm_cmpr_handle_t comparator;
static bool pulsing;

static uint32_t pulse_us(int tenths)
{
    if (tenths > SERVO_LIMIT) {
        tenths = SERVO_LIMIT;
    } else if (tenths < -SERVO_LIMIT) {
        tenths = -SERVO_LIMIT;
    }
    return (uint32_t)(SERVO_CENTER_US + SERVO_DIRECTION * tenths * SERVO_US_PER_10_DEG / 100);
}

esp_err_t servo_init(void)
{
    mcpwm_timer_config_t timer_cfg = {
        .group_id = 0,
        .clk_src = MCPWM_TIMER_CLK_SRC_DEFAULT,
        .resolution_hz = SERVO_TICK_HZ,
        .period_ticks = SERVO_PERIOD_US,
        .count_mode = MCPWM_TIMER_COUNT_MODE_UP,
    };
    ESP_RETURN_ON_ERROR(mcpwm_new_timer(&timer_cfg, &timer), TAG, "таймер");
    mcpwm_oper_handle_t oper;
    mcpwm_operator_config_t oper_cfg = {.group_id = 0};
    ESP_RETURN_ON_ERROR(mcpwm_new_operator(&oper_cfg, &oper), TAG, "оператор");
    ESP_RETURN_ON_ERROR(mcpwm_operator_connect_timer(oper, timer), TAG, "оператор і таймер");
    // Нова ширина — лише з початку періоду, щоб не зіпсувати поточний імпульс.
    mcpwm_comparator_config_t cmpr_cfg = {.flags.update_cmp_on_tez = true};
    ESP_RETURN_ON_ERROR(mcpwm_new_comparator(oper, &cmpr_cfg, &comparator), TAG, "компаратор");
    ESP_RETURN_ON_ERROR(mcpwm_comparator_set_compare_value(comparator, pulse_us(0)), TAG, "ширина");
    mcpwm_gen_handle_t gen;
    mcpwm_generator_config_t gen_cfg = {.gen_gpio_num = SERVO_GPIO};
    ESP_RETURN_ON_ERROR(mcpwm_new_generator(oper, &gen_cfg, &gen), TAG, "генератор");
    ESP_RETURN_ON_ERROR(mcpwm_generator_set_action_on_timer_event(gen,
        MCPWM_GEN_TIMER_EVENT_ACTION(MCPWM_TIMER_DIRECTION_UP, MCPWM_TIMER_EVENT_EMPTY, MCPWM_GEN_ACTION_HIGH)),
        TAG, "початок імпульсу");
    ESP_RETURN_ON_ERROR(mcpwm_generator_set_action_on_compare_event(gen,
        MCPWM_GEN_COMPARE_EVENT_ACTION(MCPWM_TIMER_DIRECTION_UP, comparator, MCPWM_GEN_ACTION_LOW)),
        TAG, "кінець імпульсу");
    return mcpwm_timer_enable(timer);
}

void servo_set_angle(int tenths)
{
    ESP_ERROR_CHECK_WITHOUT_ABORT(mcpwm_comparator_set_compare_value(comparator, pulse_us(tenths)));
}

void servo_set_pulse(bool on)
{
    if (on == pulsing) {
        return;
    }
    pulsing = on;
    // Зупинка в кінці періоду: імпульс давно закінчився, пін низький.
    ESP_ERROR_CHECK_WITHOUT_ABORT(
        mcpwm_timer_start_stop(timer, on ? MCPWM_TIMER_START_NO_STOP : MCPWM_TIMER_STOP_FULL));
}
