# Ядро Світильників: перевірка аргументів функцій світла, шлях запиту до плати й результат для
# моделі. Без мережі й заліза, тож тести в test/host збирають цей самий файл на комп'ютері.
idf_component_register(
    SRCS "lights.c"
    INCLUDE_DIRS "include"
    REQUIRES espressif__cjson
)
