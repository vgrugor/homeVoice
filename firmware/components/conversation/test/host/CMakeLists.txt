# Тести машини станів на комп'ютері, з підробленим годинником.
#   cmake -S . -B build && cmake --build build && ./build/test_conversation
cmake_minimum_required(VERSION 3.22)
project(test_conversation C)

set(COMP ${CMAKE_CURRENT_LIST_DIR}/../..)
add_executable(test_conversation test_conversation.c ${COMP}/conversation.c)
target_include_directories(test_conversation PRIVATE ${COMP}/include ${COMP}/../live/include)
target_compile_options(test_conversation PRIVATE -Wall -Wextra -Werror -fsanitize=address,undefined)
target_link_options(test_conversation PRIVATE -fsanitize=address,undefined)
