# Тести ядра Світильників на комп'ютері: ті самі lights.c і cJSON, що й у прошивці.
#   cmake -S . -B build && cmake --build build && ./build/test_lights
cmake_minimum_required(VERSION 3.22)
project(test_lights C)

set(COMP ${CMAKE_CURRENT_LIST_DIR}/../..)
set(CJSON ${COMP}/../../managed_components/espressif__cjson/cJSON)
if(NOT EXISTS ${CJSON}/cJSON.c)
    message(FATAL_ERROR "Немає cJSON у ${CJSON}. Спершу: cd firmware && idf.py reconfigure")
endif()

add_executable(test_lights test_lights.c ${COMP}/lights.c ${CJSON}/cJSON.c)
target_include_directories(test_lights PRIVATE ${COMP}/include ${CJSON})
target_compile_options(test_lights PRIVATE -Wall -Wextra -Werror -fsanitize=address,undefined)
target_link_options(test_lights PRIVATE -fsanitize=address,undefined)
target_link_libraries(test_lights PRIVATE m)
# Строгі попередження — лише для нашого коду, не для сторонньої бібліотеки.
set_source_files_properties(${CJSON}/cJSON.c PROPERTIES COMPILE_OPTIONS "-w")
