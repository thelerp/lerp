cmake_minimum_required(VERSION 3.21)
# Backwards-compatible umbrella entry point for packaging scripts targeting
# `lerp/core/settings-core`. Delegates directly to `../CMakeLists.txt`.
file(READ "${CMAKE_CURRENT_LIST_DIR}/../../VERSION" LERP_ROOT_VERSION)
string(STRIP "${LERP_ROOT_VERSION}" LERP_ROOT_VERSION)
project(SettingsCore VERSION "${LERP_ROOT_VERSION}" LANGUAGES C CXX)
include("${CMAKE_CURRENT_LIST_DIR}/../CMakeLists.txt")
