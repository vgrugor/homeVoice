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

## Компоненти

| Компонент | Що робить |
| --- | --- |
| `components/ui` | обличчя Alexa: 7 емоцій і 3 Стани на LVGL, без заліза; його ж збирає симулятор `tools/display-sim` |
| `components/live` | ядро протоколу Gemini Live: збирання повідомлень, розбір відповідей сервера в події, класифікація закриття з'єднання; без мережі й заліза. Опис функцій для моделі — `function_declarations.json` (його ж читають скрипти в `tools/llm-eval`) |
| `components/conversation` | машина станів Звернення й Сесії: події від Слова активації, програвача, Gemini Live і годинника → дії (фрази, Стани, мікрофон, з'єднання); без заліза |
| `components/display` | ST7735S через `esp_lcd` (драйвер ST7789) і задача LVGL; поки що прошивка показує Стани по черзі щосекунди |

Підлаштування екрана на платі (кольори, віддзеркалення, зсув) — константи `LCD_*` на початку `components/display/display.c`.

## Розділи флешу

| Розділ | Розмір | Для чого |
| --- | --- | --- |
| `ota_0`, `ota_1` | по 4 МБ | прошивка (два слоти під майбутнє оновлення по Wi-Fi) |
| `model` | 3 МБ | моделі ESP-SR (Слово активації) |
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
