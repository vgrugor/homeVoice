# Ядро протоколу Gemini Live: збирання повідомлень і розбір відповідей сервера.
# Без мережі й заліза, тож тести в test/host збирають цей самий файл на комп'ютері.
idf_component_register(
    SRCS "live_core.c"
    INCLUDE_DIRS "include"
    REQUIRES espressif__cjson
    EMBED_TXTFILES "function_declarations.json"
)
