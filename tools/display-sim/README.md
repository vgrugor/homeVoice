# Симулятор екрана

Показує інтерфейс HomeVoice на комп'ютері без плати: той самий `firmware/components/ui/ui.c` і та сама копія LVGL, що й у прошивці.

```bash
cd tools/display-sim
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build --target display_sim
./build/display_sim                     # вікно 160×128 ×3, Стани змінюються щодві секунди
./build/display_sim --shots shots       # знімки shots/*.ppm без вікна
```

Потрібні SDL2 (`brew install sdl2`) і LVGL у `firmware/managed_components/` — він з'являється після першої збірки прошивки (`idf.py reconfigure`).

PNG зі знімків: `sips -s format png --resampleHeight 384 shots/idle.ppm --out shots/idle.png`.
