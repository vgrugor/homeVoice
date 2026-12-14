# Машина станів Звернення й Сесії. Чиста логіка; тести — у test/host.
idf_component_register(
    SRCS "conversation.c"
    INCLUDE_DIRS "include"
    REQUIRES live
)
