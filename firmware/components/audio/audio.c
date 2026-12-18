#include "audio.h"

#include <string.h>

#include "driver/i2s_std.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/semphr.h"
#include "freertos/stream_buffer.h"
#include "freertos/task.h"

static const char *TAG = "audio";

// Піни за схемою з README.
#define MIC_BCLK 4  // SCK мікрофона
#define MIC_WS 5
#define MIC_DIN 6   // SD мікрофона
#define SPK_BCLK 15
#define SPK_WS 16
#define SPK_DOUT 7

// INMP441 видає 24 біти, вирівняні вліво в 32-бітному слоті. Зсув на 12 замість 16 дає
// підсилення ×16: на платі звичайна мова з ~30 см при зсуві 14 мала пік лише 7 % шкали.
#define MIC_SHIFT 12
// Фільтр високих частот: коефіцієнт 0,96 на 16 кГц — зріз ~100 Гц. Прибирає постійну
// складову й гул нижче 100 Гц, який на платі був основним шумом; голосу він не шкодить.
#define MIC_HPF 0.96f
#define MIC_QUEUE_CHUNKS 10                 // 1 с запасу
#define SPK_BUFFER_BYTES (AUDIO_SPK_RATE * 2 * 4)  // 4 с запасу в PSRAM
#define SPK_FRAME 480                       // 20 мс за один запис у I2S
// DMA тримає 6 × 240 кадрів = 60 мс; після останнього запису вважаємо, що звук ще грає ще стільки.
#define SPK_TAIL_US 120000

static i2s_chan_handle_t mic_chan;
static i2s_chan_handle_t spk_chan;
static StreamBufferHandle_t mic_stream;
static StreamBufferHandle_t spk_stream;
// Писати в spk_stream можуть кілька задач (фрази з головної, Відповідь із задачі WebSocket),
// а потоковий буфер FreeRTOS дозволяє лише одного, хто чекає на місце: інакше assert.
static SemaphoreHandle_t spk_write_lock;
static volatile int volume = AUDIO_DEFAULT_VOLUME;
static volatile int64_t spk_last_write_us;

static StreamBufferHandle_t psram_stream(size_t bytes, size_t trigger)
{
    uint8_t *storage = heap_caps_malloc(bytes + 1, MALLOC_CAP_SPIRAM);
    StaticStreamBuffer_t *meta = heap_caps_malloc(sizeof(*meta), MALLOC_CAP_INTERNAL);
    if (!storage || !meta) {
        return NULL;
    }
    return xStreamBufferCreateStatic(bytes, trigger, storage, meta);
}

static void mic_task(void *arg)
{
    static int32_t raw[AUDIO_MIC_CHUNK];
    static int16_t pcm[AUDIO_MIC_CHUNK];
    // Фільтр високих частот (MIC_HPF): постійна складова й гул.
    float prev_in = 0, prev_out = 0;
    for (;;) {
        size_t got = 0;
        if (i2s_channel_read(mic_chan, raw, sizeof(raw), &got, portMAX_DELAY) != ESP_OK) {
            continue;
        }
        size_t n = got / sizeof(raw[0]);
        for (size_t i = 0; i < n; i++) {
            float x = (float)(raw[i] >> MIC_SHIFT);
            float y = x - prev_in + MIC_HPF * prev_out;
            prev_in = x;
            prev_out = y;
            if (y > 32767.f) {
                y = 32767.f;
            } else if (y < -32768.f) {
                y = -32768.f;
            }
            pcm[i] = (int16_t)y;
        }
        // Якщо ніхто не читає, найстаріше просто не поміститься: новий шматок відкидаємо.
        if (xStreamBufferSpacesAvailable(mic_stream) >= n * sizeof(pcm[0])) {
            xStreamBufferSend(mic_stream, pcm, n * sizeof(pcm[0]), 0);
        }
    }
}

static void spk_task(void *arg)
{
    static int16_t buf[SPK_FRAME];
    for (;;) {
        size_t got = xStreamBufferReceive(spk_stream, buf, sizeof(buf), pdMS_TO_TICKS(20));
        if (got < sizeof(buf[0])) {
            continue;  // тиша: DMA сам шле нулі (auto_clear)
        }
        size_t n = got / sizeof(buf[0]);
        int vol = volume;
        for (size_t i = 0; i < n; i++) {
            buf[i] = (int16_t)((int32_t)buf[i] * vol / 100);
        }
        size_t written = 0;
        i2s_channel_write(spk_chan, buf, n * sizeof(buf[0]), &written, portMAX_DELAY);
        spk_last_write_us = esp_timer_get_time();
    }
}

static esp_err_t init_mic(void)
{
    i2s_chan_config_t chan = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    ESP_RETURN_ON_ERROR(i2s_new_channel(&chan, NULL, &mic_chan), TAG, "канал мікрофона");
    i2s_std_config_t cfg = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(AUDIO_MIC_RATE),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_MONO),
        .gpio_cfg = {
            .mclk = I2S_GPIO_UNUSED,
            .bclk = MIC_BCLK,
            .ws = MIC_WS,
            .dout = I2S_GPIO_UNUSED,
            .din = MIC_DIN,
        },
    };
    cfg.slot_cfg.slot_mask = I2S_STD_SLOT_LEFT;  // L/R на GND — лівий канал
    ESP_RETURN_ON_ERROR(i2s_channel_init_std_mode(mic_chan, &cfg), TAG, "режим мікрофона");
    return i2s_channel_enable(mic_chan);
}

static esp_err_t init_speaker(void)
{
    i2s_chan_config_t chan = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_1, I2S_ROLE_MASTER);
    chan.auto_clear_after_cb = true;  // коли даних немає, у підсилювач ідуть нулі, а не старий звук
    ESP_RETURN_ON_ERROR(i2s_new_channel(&chan, &spk_chan, NULL), TAG, "канал динаміка");
    i2s_std_config_t cfg = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(AUDIO_SPK_RATE),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO),
        .gpio_cfg = {
            .mclk = I2S_GPIO_UNUSED,
            .bclk = SPK_BCLK,
            .ws = SPK_WS,
            .dout = SPK_DOUT,
            .din = I2S_GPIO_UNUSED,
        },
    };
    // MAX98357A за замовчуванням грає (L+R)/2: моно-звук шлемо в обидва канали, інакше вдвічі тихіше.
    cfg.slot_cfg.slot_mask = I2S_STD_SLOT_BOTH;
    ESP_RETURN_ON_ERROR(i2s_channel_init_std_mode(spk_chan, &cfg), TAG, "режим динаміка");
    return i2s_channel_enable(spk_chan);
}

esp_err_t audio_init(void)
{
    mic_stream = psram_stream(MIC_QUEUE_CHUNKS * AUDIO_MIC_CHUNK * sizeof(int16_t), AUDIO_MIC_CHUNK * sizeof(int16_t));
    spk_stream = psram_stream(SPK_BUFFER_BYTES, 1);
    spk_write_lock = xSemaphoreCreateMutex();
    if (!mic_stream || !spk_stream || !spk_write_lock) {
        return ESP_ERR_NO_MEM;
    }
    ESP_RETURN_ON_ERROR(init_mic(), TAG, "мікрофон");
    ESP_RETURN_ON_ERROR(init_speaker(), TAG, "динамік");
    if (xTaskCreate(mic_task, "mic", 4096, NULL, 6, NULL) != pdPASS ||
        xTaskCreate(spk_task, "spk", 4096, NULL, 7, NULL) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    ESP_LOGI(TAG, "Мікрофон %d Гц, динамік %d Гц, гучність %d %%", AUDIO_MIC_RATE, AUDIO_SPK_RATE, volume);
    return ESP_OK;
}

bool audio_mic_read(int16_t *out, TickType_t timeout)
{
    const size_t want = AUDIO_MIC_CHUNK * sizeof(int16_t);
    size_t got = 0;
    TickType_t start = xTaskGetTickCount();
    while (got < want) {
        TickType_t spent = xTaskGetTickCount() - start;
        if (spent > timeout) {
            return false;
        }
        got += xStreamBufferReceive(mic_stream, (uint8_t *)out + got, want - got, timeout - spent);
    }
    return true;
}

void audio_mic_flush(void)
{
    xStreamBufferReset(mic_stream);
}

size_t audio_play(const void *pcm, size_t bytes, TickType_t timeout)
{
    bytes &= ~(size_t)1;  // лише цілі відліки
    size_t sent = 0;
    TickType_t start = xTaskGetTickCount();
    if (xSemaphoreTake(spk_write_lock, timeout) != pdTRUE) {
        return 0;
    }
    while (sent < bytes) {
        TickType_t spent = xTaskGetTickCount() - start;
        if (spent > timeout) {
            break;
        }
        sent += xStreamBufferSend(spk_stream, (const uint8_t *)pcm + sent, bytes - sent, timeout - spent);
    }
    xSemaphoreGive(spk_write_lock);
    return sent;
}

bool audio_is_playing(void)
{
    return !xStreamBufferIsEmpty(spk_stream) || esp_timer_get_time() - spk_last_write_us < SPK_TAIL_US;
}

bool audio_play_wait(TickType_t timeout)
{
    TickType_t start = xTaskGetTickCount();
    while (audio_is_playing()) {
        if (xTaskGetTickCount() - start > timeout) {
            return false;
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    return true;
}

void audio_set_volume(int percent)
{
    volume = percent < 0 ? 0 : percent > AUDIO_MAX_VOLUME ? AUDIO_MAX_VOLUME : percent;
}

int audio_get_volume(void)
{
    return volume;
}
