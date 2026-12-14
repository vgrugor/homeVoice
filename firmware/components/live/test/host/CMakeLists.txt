# Тести ядра Gemini Live на комп'ютері: ті самі live_core.c і cJSON, що й у прошивці.
#   cmake -S . -B build && cmake --build build && ./build/test_live
cmake_minimum_required(VERSION 3.22)
project(test_live C)

set(LIVE ${CMAKE_CURRENT_LIST_DIR}/../..)
set(CJSON ${LIVE}/../../managed_components/espressif__cjson/cJSON)
if(NOT EXISTS ${CJSON}/cJSON.c)
    message(FATAL_ERROR "Немає cJSON у ${CJSON}. Спершу: cd firmware && idf.py reconfigure")
endif()

add_executable(test_live test_live.c ${LIVE}/live_core.c ${CJSON}/cJSON.c)
target_include_directories(test_live PRIVATE ${LIVE}/include ${CJSON})
target_compile_options(test_live PRIVATE -Wall -Wextra -Werror -fsanitize=address,undefined)
target_link_options(test_live PRIVATE -fsanitize=address,undefined)
# Строгі попередження — лише для нашого коду, не для сторонньої бібліотеки.
set_source_files_properties(${CJSON}/cJSON.c PROPERTIES COMPILE_OPTIONS "-w")
target_compile_definitions(test_live PRIVATE
    FIXTURES_DIR="${LIVE}/test/fixtures"
    DECLARATIONS_PATH="${LIVE}/function_declarations.json")
