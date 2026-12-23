# Тести Нахилу Голови на комп'ютері.
#   cmake -S . -B build && cmake --build build && ./build/test_head
cmake_minimum_required(VERSION 3.22)
project(test_head C)

set(COMP ${CMAKE_CURRENT_LIST_DIR}/../..)
add_executable(test_head test_head.c ${COMP}/head.c)
target_include_directories(test_head PRIVATE ${COMP}/include)
target_compile_options(test_head PRIVATE -Wall -Wextra -Werror -fsanitize=address,undefined)
target_link_options(test_head PRIVATE -fsanitize=address,undefined)
