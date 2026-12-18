# Тести таймерів на комп'ютері, з підробленим годинником.
#   cmake -S . -B build && cmake --build build && ./build/test_timers
cmake_minimum_required(VERSION 3.22)
project(test_timers C)

set(COMP ${CMAKE_CURRENT_LIST_DIR}/../..)
add_executable(test_timers test_timers.c ${COMP}/timers.c)
target_include_directories(test_timers PRIVATE ${COMP}/include)
target_compile_options(test_timers PRIVATE -Wall -Wextra -Werror -fsanitize=address,undefined)
target_link_options(test_timers PRIVATE -fsanitize=address,undefined)
