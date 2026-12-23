cmake_minimum_required(VERSION 3.16)

# The repository root is the libimage component; its folder must keep that name.
# PlatformIO passes this list too, hence APPEND.
list(APPEND EXTRA_COMPONENT_DIRS "${CMAKE_CURRENT_LIST_DIR}/../..")
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(libimage_bench)
