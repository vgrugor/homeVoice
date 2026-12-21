# Функція get_power

Status: ready-for-agent
Blocked by: 03

## Що зробити

- `get_power` у `function_declarations.json` і `run_tool`; відповідь — за [spec.md](../spec.md).
- `system_prompt.md`: коли кликати `get_power`, а коли функції Світильника; про заряд акумуляторів чесно казати, що не знає.
- Випадки в `tools/llm-eval/cases.json`.

## Готово, коли

- у llm-eval «Чи є світло?», «Коли вимкнули світло?», «Як довго не було світла?» ведуть до `get_power`, а «Вимкни світло на вулиці» і «Чи горить світло надворі?» — до функцій Світильника;
- на платі те саме перевірено голосом через `tools/voice-check/talk.py`, з Мережею й без неї.
