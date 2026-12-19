# Тести ядра Прогнозу на комп'ютері: ті самі weather.c і cJSON, що й у прошивці.
#   cmake -S . -B build && cmake --build build && ./build/test_weather
cmake_minimum_required(VERSION 3.22)
project(test_weather C)

set(COMP ${CMAKE_CURRENT_LIST_DIR}/../..)
set(CJSON ${COMP}/../../managed_components/espressif__cjson/cJSON)
if(NOT EXISTS ${CJSON}/cJSON.c)
    message(FATAL_ERROR "Немає cJSON у ${CJSON}. Спершу: cd firmware && idf.py reconfigure")
endif()

add_executable(test_weather test_weather.c ${COMP}/weather.c ${CJSON}/cJSON.c)
target_include_directories(test_weather PRIVATE ${COMP}/include ${CJSON})
target_compile_options(test_weather PRIVATE -Wall -Wextra -Werror -fsanitize=address,undefined)
target_link_options(test_weather PRIVATE -fsanitize=address,undefined)
target_link_libraries(test_weather PRIVATE m)
# Строгі попередження — лише для нашого коду, не для сторонньої бібліотеки.
set_source_files_properties(${CJSON}/cJSON.c PROPERTIES COMPILE_OPTIONS "-w")
target_compile_definitions(test_weather PRIVATE FIXTURES_DIR="${COMP}/test/fixtures")
