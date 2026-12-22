# Тести Мережі й Відключень на комп'ютері.
#   cmake -S . -B build && cmake --build build && ./build/test_power
cmake_minimum_required(VERSION 3.22)
project(test_power C)

set(COMP ${CMAKE_CURRENT_LIST_DIR}/../..)
add_executable(test_power test_power.c ${COMP}/power.c)
target_include_directories(test_power PRIVATE ${COMP}/include)
target_compile_options(test_power PRIVATE -Wall -Wextra -Werror -fsanitize=address,undefined)
target_link_options(test_power PRIVATE -fsanitize=address,undefined)
