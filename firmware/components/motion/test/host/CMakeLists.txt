# Тести логіки руху й Тихих годин на комп'ютері.
#   cmake -S . -B build && cmake --build build && ./build/test_motion
cmake_minimum_required(VERSION 3.22)
project(test_motion C)

set(COMP ${CMAKE_CURRENT_LIST_DIR}/../..)
add_executable(test_motion test_motion.c ${COMP}/motion.c)
target_include_directories(test_motion PRIVATE ${COMP}/include)
target_compile_options(test_motion PRIVATE -Wall -Wextra -Werror -fsanitize=address,undefined)
target_link_options(test_motion PRIVATE -fsanitize=address,undefined)
