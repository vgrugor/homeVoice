# Прошивка HomeVoice

ESP-IDF v6.1.1, плата ESP32-S3-DevKitC-1 N16R8 (16 МБ флешу, 8 МБ PSRAM). Чому без Arduino — [ADR-0001](../docs/adr/0001-esp-idf-without-arduino.md).

## Перший раз

```bash
cp main/secrets.example.h main/secrets.h    # і вписати Wi-Fi та ключ Gemini
```

`secrets.h` у `.gitignore`. Без нього прошивка теж збирається, але з порожніми значеннями з прикладу.

## Зібрати й прошити

```bash
source ~/.espressif/tools/activate_idf_v6.1.1.sh
unset IDF_COMPONENT_LOCAL_STORAGE_URL    # EIM вказує тут локальну папку, і LVGL не завантажується з реєстру
cd firmware
idf.py build
idf.py -p /dev/cu.ВАШ_ПОРТ flash monitor      # вихід: Ctrl+]
```

Налаштування за замовчуванням лежать у `sdkconfig.defaults`, таблиця розділів — у `partitions.csv`. Після зміни `sdkconfig.defaults` видаліть `sdkconfig`, щоб він перегенерувався.

## Що вбудовано в прошивку

- `tools/llm-eval/system_prompt.md` — системна інструкція Alexa. Її ж перевіряють скрипти в `tools/llm-eval`.
- `assets/fonts/Montserrat-SemiBold.ttf` — шрифт підписів з кирилицею (SIL OFL, див. `assets/fonts/OFL.txt`).
- `assets/phrases/listen_1.pcm` — одна Заготовлена фраза для перевірки динаміка; решту підключимо разом із повним циклом Звернення.

## Як працює зараз

Зараз після запуску прошивка підключається до Wi-Fi і працює як асистент (`main/app.c` над машиною станів `components/conversation`): на «Alexa» звучить «Слухаю», звук запитання йде в Gemini Live, Відповідь грає в динаміку. Сесія лишається відкритою між Зверненнями (Alexa пам'ятає розмову) і закривається після 110 с тиші. У журналі видно, що почула й що каже Alexa, рівень сигналу Wi-Fi, швидкість прийому й час до першого звуку Відповіді. Раз на хвилину — скільки процесора забирає WakeNet.

Потрібен добрий сигнал Wi-Fi: на −75 дБм з'єднання з Google не відкривалися або рвалися посеред Відповіді, на −44 дБм усе працює.

Перевірка заліза вмикається константою `RUN_HARDWARE_SELF_TEST` у `main/main.c` (1 — перед прослуховуванням):

1. динамік: тон 440 Гц (1 с), потім фраза «Слухаю»;
2. мікрофон: запис 3 с (на екрані Стан «слухаю» — говоріть), у журналі пік і RMS;
3. повтор запису через динамік, і запис base64-рядками в журнал;
4. екран: 7 емоцій по черзі, потім спокій.

Щоб повторити, натисніть RESET. Зберегти запис мікрофона у WAV на комп'ютері:

```bash
python tools/audio/pull_recording.py --port /dev/cu.ВАШ_ПОРТ --out mic.wav   # з активованим ESP-IDF
```

Динамік — 8 Ом 0,5 Вт, а MAX98357A від 5 В видає до ~1,8 Вт. Тому гучність обмежено програмно: за замовчуванням 70 % (`AUDIO_DEFAULT_VOLUME`), і вище 80 % (`AUDIO_MAX_VOLUME`, ~0,5 Вт на синусі повної шкали) вона не піднімається (обидві в `components/audio/include/audio.h`).

## Компоненти

| Компонент | Що робить |
| --- | --- |
| `components/ui` | обличчя Alexa: 7 емоцій і 3 Стани на LVGL, без заліза; його ж збирає симулятор `tools/display-sim` |
| `components/live` | ядро протоколу Gemini Live: збирання повідомлень, розбір відповідей сервера в події, класифікація закриття з'єднання; без мережі й заліза. Опис функцій для моделі — `function_declarations.json` (його ж читають скрипти в `tools/llm-eval`) |
| `components/timers` | Таймери й Дзвінки: до 5 Таймерів, черга Дзвінків, цикл «сигнал → Оголошення → 1 хв паузи» ×3, зупинка Зверненням; без заліза, тести в `test/host` |
| `components/conversation` | машина станів Звернення й Сесії: події від Слова активації, програвача, Gemini Live і годинника → дії (фрази, Стани, мікрофон, з'єднання); без заліза |
| `components/display` | ST7735S через `esp_lcd` (драйвер ST7789) і задача LVGL |
| `components/wakeword` | Слово активації «Alexa»: ESP-SR WakeNet10 (`wn10_alexa`, поріг 0,50) на другому ядрі, на шматках із мікрофона; поки грає динамік, шматки пропускаються; вимкнене — мікрофон не читає |
| `components/net` | Wi-Fi у режимі станції з `secrets.h`, перепідключення з паузою 1→30 с; якщо мережу не знайдено — список видимих мереж у журнал |
| `components/live_client` | з'єднання з Gemini Live: WebSocket через TLS (`espressif/esp_websocket_client`), `setup`, звук мікрофона, відповіді на виклики функцій; повідомлення сервера збираються в PSRAM і йдуть у `components/live` |
| `components/audio` | мікрофон INMP441 (I2S0, 16 кГц) і динамік через MAX98357A (I2S1, 24 кГц): черга шматків по 100 мс, кільцевий буфер відтворення в PSRAM, програмна гучність, прапорець «динамік грає» |

Підлаштування екрана на платі (кольори, віддзеркалення, зсув) — константи `LCD_*` на початку `components/display/display.c`.

## Розділи флешу

| Розділ | Розмір | Для чого |
| --- | --- | --- |
| `ota_0`, `ota_1` | по 4 МБ | прошивка (два слоти під майбутнє оновлення по Wi-Fi) |
| `model` | 3 МБ | моделі ESP-SR (Слово активації): `idf.py flash` сам записує туди `srmodels.bin` (~1,5 МБ) |
| `storage` | ~4,9 МБ | запас |

## Тести на комп'ютері

Ядро Gemini Live перевіряється на справжніх сесіях, записаних `tools/llm-eval/record_live.py` у `components/live/test/fixtures`:

```bash
cd components/live/test/host
cmake -S . -B build && cmake --build build && ./build/test_live
```

Машина станів перевіряється сценаріями з підробленим годинником:

```bash
cd components/conversation/test/host
cmake -S . -B build && cmake --build build && ./build/test_conversation
```
