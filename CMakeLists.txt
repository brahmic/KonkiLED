# The following lines of boilerplate have to be in your project's
# CMakeLists in this exact order for cmake to work correctly
cmake_minimum_required(VERSION 3.16)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
# "Trim" the build. Include the minimal set of components, main, and anything it depends on.
idf_build_set_property(MINIMAL_BUILD ON)
project(KonkiLED)

# Web UI (SPA) is built into LittleFS partition `storage` from `web/dist`.
# Requires managed component `joltwallet/littlefs`.
littlefs_create_partition_image(storage web/dist FLASH_IN_PROJECT)
