# Симулятор екрана HomeVoice: той самий components/ui/ui.c і та сама копія LVGL,
# що й у прошивці, лише замість ST7735 — вікно SDL2 або знімки у файли.
cmake_minimum_required(VERSION 3.22)
project(display_sim C)

set(FIRMWARE ${CMAKE_CURRENT_LIST_DIR}/../../firmware)
set(LVGL_DIR ${FIRMWARE}/managed_components/lvgl__lvgl)
if(NOT EXISTS ${LVGL_DIR}/CMakeLists.txt)
    message(FATAL_ERROR "Немає LVGL у ${LVGL_DIR}. Спершу: cd firmware && idf.py reconfigure")
endif()

find_package(SDL2 REQUIRED)

set(LV_BUILD_CONF_PATH ${CMAKE_CURRENT_LIST_DIR}/lv_conf.h CACHE PATH "" FORCE)
add_subdirectory(${LVGL_DIR} lvgl EXCLUDE_FROM_ALL)
target_link_libraries(lvgl PUBLIC SDL2::SDL2)

add_executable(display_sim main.c ${FIRMWARE}/components/ui/ui.c)
target_include_directories(display_sim PRIVATE ${FIRMWARE}/components/ui/include)
target_compile_definitions(display_sim PRIVATE
    FONT_PATH="${FIRMWARE}/assets/fonts/Montserrat-SemiBold.ttf")
target_link_libraries(display_sim PRIVATE lvgl SDL2::SDL2)
