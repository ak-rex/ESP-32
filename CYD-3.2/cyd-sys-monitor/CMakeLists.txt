cmake_minimum_required(VERSION 3.16)

set(PROJECT_VER "0.3")
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
idf_build_set_property(DEPENDENCIES_LOCK dependencies.lock.${IDF_TARGET})
project(cyd_sys_monitor)
