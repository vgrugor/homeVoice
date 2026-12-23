# Привід і прошивка

Status: ready-for-agent
Blocked by: 01, 02

## Що зробити

- `components/servo`: MCPWM на GPIO21, за прикладом ESP-IDF `examples/peripherals/mcpwm/mcpwm_servo_control`.
- `main/app.c`: `head_task`, обставини для ядра, пропуск фронтів GPIO14 під час власного руху; Нахил у журналі.
- Документи: README.md, firmware/README.md, `docs/images/wiring.svg`.

## Готово, коли

- на макетці пройдено перевірки зі [spec.md](../spec.md), крім тих, що потребують корпусу; голосові — через `tools/voice-check/talk.py`;
- яскравість екрана змінюється, як раніше.
