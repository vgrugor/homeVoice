# Ядро Прогнозу: розбір відповіді Open-Meteo і результат get_weather. Без мережі й заліза,
# тож тести в test/host збирають цей самий файл на комп'ютері.
idf_component_register(
    SRCS "weather.c"
    INCLUDE_DIRS "include"
    REQUIRES espressif__cjson
)
