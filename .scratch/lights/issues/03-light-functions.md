# Функції світла, інструкція і перевірка голосом

Status: ready-for-agent
Blocked by: 02

## Що зробити

- `components/live/function_declarations.json`: `get_lights`, `set_light`, `set_light_timer`, `BLOCKING`, `place` — enum лише з `outdoor`, описи українською з назвами ліхтарів (зі spec.md, розділи «Зони на вулиці» і «Функції для моделі»).
- `app.c`, `run_tool()`: гілки для трьох функцій → `components/lights` → `lights_fetch` → `live_client_send_tool_response`.
- `tools/llm-eval/system_prompt.md`: правила зі spec.md (пункт 7).
- `chat.py` / `eval.py`: імітація плат освітлення; випадки в `cases.json`: увімкнути на половину, кожен ліхтар його назвами (гараж, стіл, турнік), таймер і скасування, температура надворі, світло в шафі → пояснення без виклику.
- Перезаписати фікстури `components/live/test/fixtures` (`record_live.py`), бо змінився опис функцій.
- **Місце**, **Світильник** і **Зона** в `GLOSSARY.md`.

## Готово, коли

- усі пункти «Як перевірити зріз» зі spec.md пройдено голосом на платі через `tools/voice-check/talk.py`;
- таймери, погода й `get_time` працюють, як раніше.
