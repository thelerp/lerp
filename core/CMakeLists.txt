cmake_minimum_required(VERSION 3.21)
set(_lerp_core_dir "${CMAKE_CURRENT_LIST_DIR}")
if(CMAKE_CURRENT_SOURCE_DIR STREQUAL CMAKE_CURRENT_LIST_DIR)
    file(READ "${_lerp_core_dir}/../VERSION" LERP_ROOT_VERSION)
    string(STRIP "${LERP_ROOT_VERSION}" LERP_ROOT_VERSION)
    project(LerpCore VERSION "${LERP_ROOT_VERSION}" LANGUAGES C CXX)
endif()

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

# Place all shared libraries and executables in the top-level build dir so
# $ORIGIN RPATHs, packaging scripts, and arch-contract checks find them cleanly.
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")

include(CheckCXXCompilerFlag)
check_cxx_compiler_flag("-fhardened" LERP_HAVE_FHARDENED)
if(LERP_HAVE_FHARDENED)
    add_compile_options($<$<COMPILE_LANGUAGE:CXX>:-fhardened>)
endif()

include(GNUInstallDirs)

option(SETTINGSCORE_BUILD_TESTS "Build the LerpCore QtTest suites" ON)
option(SETTINGSCORE_INSTALL_SYSHELPER "Install lerp-syshelper D-Bus and Polkit files" OFF)

if(SETTINGSCORE_BUILD_TESTS)
    enable_testing()
endif()

add_library(lerp_core_common INTERFACE)
target_include_directories(lerp_core_common INTERFACE
    "${_lerp_core_dir}/common"
)

add_subdirectory("${_lerp_core_dir}/settings" "${CMAKE_BINARY_DIR}/settings")
add_subdirectory("${_lerp_core_dir}/files" "${CMAKE_BINARY_DIR}/files")
add_subdirectory("${_lerp_core_dir}/system" "${CMAKE_BINARY_DIR}/system")

include(CMakePackageConfigHelpers)
configure_package_config_file(
    "${_lerp_core_dir}/cmake/LerpCoreConfig.cmake.in"
    "${CMAKE_BINARY_DIR}/LerpCoreConfig.cmake"
    INSTALL_DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/LerpCore"
)
write_basic_package_version_file(
    "${CMAKE_BINARY_DIR}/LerpCoreConfigVersion.cmake"
    VERSION "${PROJECT_VERSION}"
    COMPATIBILITY SameMajorVersion
)
install(FILES
    "${CMAKE_BINARY_DIR}/LerpCoreConfig.cmake"
    "${CMAKE_BINARY_DIR}/LerpCoreConfigVersion.cmake"
    DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/LerpCore"
    COMPONENT Runtime
)

if(SETTINGSCORE_BUILD_TESTS)
    add_test(
        NAME tst_arch_contract
        COMMAND /bin/sh "${_lerp_core_dir}/tests/arch-contract.sh"
            "${CMAKE_BINARY_DIR}"
            "${_lerp_core_dir}"
    )
endif()
