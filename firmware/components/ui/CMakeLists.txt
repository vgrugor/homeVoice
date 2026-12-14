# Інтерфейс на екрані: лише LVGL, без заліза. Той самий ui.c збирає симулятор
# у tools/display-sim, тож вигляд можна перевірити на комп'ютері.
idf_component_register(
    SRCS "ui.c"
    INCLUDE_DIRS "include"
    REQUIRES lvgl__lvgl
)
