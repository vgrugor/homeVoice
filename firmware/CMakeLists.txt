# Прошивка HomeVoice: ESP-IDF без Arduino (ADR-0001).
cmake_minimum_required(VERSION 3.22)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
# Збирати лише main і те, від чого він залежить.
idf_build_set_property(MINIMAL_BUILD ON)
project(homevoice)
