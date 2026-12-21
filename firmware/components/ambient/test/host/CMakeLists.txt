# Тести Освітленості на комп'ютері.
#   cmake -S . -B build && cmake --build build && ./build/test_ambient
cmake_minimum_required(VERSION 3.22)
project(test_ambient C)

set(COMP ${CMAKE_CURRENT_LIST_DIR}/../..)
add_executable(test_ambient test_ambient.c ${COMP}/ambient.c)
target_include_directories(test_ambient PRIVATE ${COMP}/include)
target_compile_options(test_ambient PRIVATE -Wall -Wextra -Werror -fsanitize=address,undefined)
target_link_options(test_ambient PRIVATE -fsanitize=address,undefined)
