// ST7735S через драйвер ST7789 з esp_lcd: обидва контролери розуміють ті самі
// команди MIPI DCS. Що треба буде підібрати на платі: порядок кольорів (BGR/RGB),
// інверсію, віддзеркалення та зсув (gap) — усе зібрано в константах нижче.
#include "display.h"

#include "driver/gpio.h"
#include "driver/ledc.h"
#include "driver/spi_master.h"
#include "esp_heap_caps.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_st7789.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lvgl.h"

static const char *TAG = "display";

// Піни з документа з вимогами.
#define PIN_SCK   12
#define PIN_MOSI  11
#define PIN_CS    10
#define PIN_DC    9
#define PIN_RST   8
#define PIN_BACKLIGHT 2   // база PNP-транзистора в плюсі підсвітки: низький рівень вмикає

// ШІМ підсвітки: частота вища за чутну, щоб не свистіло в мікрофон.
#define BACKLIGHT_HZ      25000
#define BACKLIGHT_BITS    LEDC_TIMER_10_BIT
#define BACKLIGHT_MAX     (1 << 10)
#define BACKLIGHT_CHANNEL LEDC_CHANNEL_0

#define LCD_HOST      SPI2_HOST
#define LCD_PCLK_HZ   (20 * 1000 * 1000)
#define LCD_W         160   // горизонтальна орієнтація
#define LCD_H         128
#define LCD_SWAP_XY   true
#define LCD_MIRROR_X  false
#define LCD_MIRROR_Y  true
#define LCD_GAP_X     0
#define LCD_GAP_Y     0
#define LCD_INVERT    false
#define LCD_RGB_ORDER LCD_RGB_ELEMENT_ORDER_BGR

#define BUF_LINES     32
#define TASK_STACK    6144
#define TASK_PRIO     4

static esp_lcd_panel_handle_t panel;
static lv_display_t *disp;
static SemaphoreHandle_t lvgl_lock;

extern const uint8_t font_start[] asm("_binary_Montserrat_SemiBold_ttf_start");
extern const uint8_t font_end[] asm("_binary_Montserrat_SemiBold_ttf_end");

static uint32_t tick_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

static bool on_trans_done(esp_lcd_panel_io_handle_t io, esp_lcd_panel_io_event_data_t *e, void *ctx)
{
    (void)io;
    (void)e;
    lv_display_flush_ready((lv_display_t *)ctx);
    return false;
}

static void flush(lv_display_t *d, const lv_area_t *a, uint8_t *px)
{
    (void)d;
    esp_lcd_panel_draw_bitmap(panel, a->x1, a->y1, a->x2 + 1, a->y2 + 1, px);
}

static void lvgl_task(void *arg)
{
    (void)arg;
    for (;;) {
        xSemaphoreTake(lvgl_lock, portMAX_DELAY);
        uint32_t wait = lv_timer_handler();
        xSemaphoreGive(lvgl_lock);
        if (wait < 5) {
            wait = 5;
        } else if (wait > 50) {
            wait = 50;
        }
        vTaskDelay(pdMS_TO_TICKS(wait));
    }
}

static esp_err_t backlight_init(void)
{
    ledc_timer_config_t timer = {
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .duty_resolution = BACKLIGHT_BITS,
        .timer_num = LEDC_TIMER_0,
        .freq_hz = BACKLIGHT_HZ,
        .clk_cfg = LEDC_AUTO_CLK,
    };
    ESP_RETURN_ON_ERROR(ledc_timer_config(&timer), TAG, "таймер підсвітки");
    ledc_channel_config_t channel = {
        .gpio_num = PIN_BACKLIGHT,
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .channel = BACKLIGHT_CHANNEL,
        .timer_sel = LEDC_TIMER_0,
        .duty = BACKLIGHT_MAX,
        .flags.output_invert = 1,
    };
    return ledc_channel_config(&channel);
}

esp_err_t display_init(void)
{
    ESP_RETURN_ON_ERROR(backlight_init(), TAG, "підсвітка");
    spi_bus_config_t bus = {
        .sclk_io_num = PIN_SCK,
        .mosi_io_num = PIN_MOSI,
        .miso_io_num = -1,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = LCD_W * BUF_LINES * sizeof(uint16_t),
    };
    ESP_RETURN_ON_ERROR(spi_bus_initialize(LCD_HOST, &bus, SPI_DMA_CH_AUTO), TAG, "SPI");

    lv_init();
    lv_tick_set_cb(tick_ms);
    disp = lv_display_create(LCD_W, LCD_H);

    esp_lcd_panel_io_handle_t io;
    esp_lcd_panel_io_spi_config_t io_cfg = {
        .cs_gpio_num = PIN_CS,
        .dc_gpio_num = PIN_DC,
        .spi_mode = 0,
        .pclk_hz = LCD_PCLK_HZ,
        .trans_queue_depth = 10,
        .on_color_trans_done = on_trans_done,
        .user_ctx = disp,
        .lcd_cmd_bits = 8,
        .lcd_param_bits = 8,
    };
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)LCD_HOST, &io_cfg, &io),
                        TAG, "panel IO");

    esp_lcd_panel_dev_config_t panel_cfg = {
        .reset_gpio_num = PIN_RST,
        .rgb_ele_order = LCD_RGB_ORDER,
        .bits_per_pixel = 16,
    };
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_st7789(io, &panel_cfg, &panel), TAG, "panel");
    esp_lcd_panel_reset(panel);
    esp_lcd_panel_init(panel);
    esp_lcd_panel_invert_color(panel, LCD_INVERT);
    esp_lcd_panel_swap_xy(panel, LCD_SWAP_XY);
    esp_lcd_panel_mirror(panel, LCD_MIRROR_X, LCD_MIRROR_Y);
    esp_lcd_panel_set_gap(panel, LCD_GAP_X, LCD_GAP_Y);
    esp_lcd_panel_disp_on_off(panel, true);

    // Контролер чекає старший байт пікселя першим.
    lv_display_set_color_format(disp, LV_COLOR_FORMAT_RGB565_SWAPPED);
    size_t buf_size = LCD_W * BUF_LINES * sizeof(uint16_t);
    void *buf1 = heap_caps_malloc(buf_size, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    void *buf2 = heap_caps_malloc(buf_size, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    if (!buf1 || !buf2) {
        ESP_LOGE(TAG, "Немає DMA-пам'яті під буфери екрана");
        return ESP_ERR_NO_MEM;
    }
    lv_display_set_buffers(disp, buf1, buf2, buf_size, LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(disp, flush);

    ui_init(font_start, (size_t)(font_end - font_start));

    lvgl_lock = xSemaphoreCreateMutex();
    if (xTaskCreate(lvgl_task, "lvgl", TASK_STACK, NULL, TASK_PRIO, NULL) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    ESP_LOGI(TAG, "Екран %dx%d готовий", LCD_W, LCD_H);
    return ESP_OK;
}

void display_show_phase(ui_phase_t phase)
{
    xSemaphoreTake(lvgl_lock, portMAX_DELAY);
    ui_show_phase(phase);
    xSemaphoreGive(lvgl_lock);
}

void display_show_idle(void)
{
    xSemaphoreTake(lvgl_lock, portMAX_DELAY);
    ui_show_idle();
    xSemaphoreGive(lvgl_lock);
}

void display_show_emotion(ui_emotion_t emotion)
{
    xSemaphoreTake(lvgl_lock, portMAX_DELAY);
    ui_show_emotion(emotion);
    xSemaphoreGive(lvgl_lock);
}

void display_set_countdown(const char *text)
{
    xSemaphoreTake(lvgl_lock, portMAX_DELAY);
    ui_set_countdown(text);
    xSemaphoreGive(lvgl_lock);
}

void display_show_ring(const char *timer_label)
{
    xSemaphoreTake(lvgl_lock, portMAX_DELAY);
    ui_show_ring(timer_label);
    xSemaphoreGive(lvgl_lock);
}

void display_clear_ring(void)
{
    xSemaphoreTake(lvgl_lock, portMAX_DELAY);
    ui_clear_ring();
    xSemaphoreGive(lvgl_lock);
}

void display_show_text(const char *text)
{
    xSemaphoreTake(lvgl_lock, portMAX_DELAY);
    ui_show_text(text);
    xSemaphoreGive(lvgl_lock);
}

void display_set_session(int remaining_permille)
{
    xSemaphoreTake(lvgl_lock, portMAX_DELAY);
    ui_set_session(remaining_permille);
    xSemaphoreGive(lvgl_lock);
}

void display_set_asleep(bool asleep)
{
    xSemaphoreTake(lvgl_lock, portMAX_DELAY);
    ui_set_asleep(asleep);
    xSemaphoreGive(lvgl_lock);
}

void display_set_on_battery(bool on)
{
    xSemaphoreTake(lvgl_lock, portMAX_DELAY);
    ui_set_on_battery(on);
    xSemaphoreGive(lvgl_lock);
}

void display_set_brightness(int permille)
{
    ledc_set_duty(LEDC_LOW_SPEED_MODE, BACKLIGHT_CHANNEL, (uint32_t)(permille * BACKLIGHT_MAX / 1000));
    ledc_update_duty(LEDC_LOW_SPEED_MODE, BACKLIGHT_CHANNEL);
}
