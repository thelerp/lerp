cmake_minimum_required(VERSION 3.21)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    file(READ "${CMAKE_CURRENT_SOURCE_DIR}/../../VERSION" LERP_ROOT_VERSION)
    string(STRIP "${LERP_ROOT_VERSION}" LERP_ROOT_VERSION)
    project(LerpSettings VERSION "${LERP_ROOT_VERSION}" LANGUAGES C CXX)
    set(CMAKE_CXX_STANDARD 23)
    set(CMAKE_CXX_STANDARD_REQUIRED ON)
    set(CMAKE_CXX_EXTENSIONS OFF)
    set(CMAKE_POSITION_INDEPENDENT_CODE ON)
    include(CheckCXXCompilerFlag)
    check_cxx_compiler_flag("-fhardened" LERP_HAVE_FHARDENED)
    if(LERP_HAVE_FHARDENED)
        add_compile_options($<$<COMPILE_LANGUAGE:CXX>:-fhardened>)
    endif()
    include(GNUInstallDirs)
    option(SETTINGSCORE_BUILD_TESTS "Build the LerpSettings QtTest suites" ON)
    if(SETTINGSCORE_BUILD_TESTS)
        enable_testing()
    endif()
endif()

find_package(Qt6 6.4 REQUIRED COMPONENTS Core DBus)
qt_standard_project_setup(REQUIRES 6.4)

set(SETTINGSCORE_SCHEMA_DIR
    "${CMAKE_CURRENT_SOURCE_DIR}/schema"
    CACHE PATH "Directory containing defaults.json and schema.json")

foreach(file defaults.json schema.json)
    if(NOT EXISTS "${SETTINGSCORE_SCHEMA_DIR}/${file}")
        message(FATAL_ERROR "LerpSettings: missing ${SETTINGSCORE_SCHEMA_DIR}/${file}")
    endif()
endforeach()

file(READ "${SETTINGSCORE_SCHEMA_DIR}/defaults.json" SETTINGSCORE_DEFAULTS_JSON)
file(READ "${SETTINGSCORE_SCHEMA_DIR}/schema.json" SETTINGSCORE_SCHEMA_JSON)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${SETTINGSCORE_SCHEMA_DIR}/defaults.json"
    "${SETTINGSCORE_SCHEMA_DIR}/schema.json")
configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/src/EmbeddedData.h.in"
    "${CMAKE_CURRENT_BINARY_DIR}/EmbeddedData.h"
    @ONLY)
include(cmake/GenerateSchemaKeys.cmake)
include(cmake/GenerateTypedSettings.cmake)

add_library(settings_core STATIC
    src/Defaults.cpp
    src/Defaults.h
    src/Schema.cpp
    src/Schema.h
)
target_include_directories(settings_core
    PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
        "${CMAKE_CURRENT_BINARY_DIR}"
)
target_link_libraries(settings_core PUBLIC Qt6::Core)

# Headless settings core shared library (Qt6::Core + Qt6::DBus only).
add_library(lerp_settings_core SHARED
    src/ConfigStore.cpp
    src/ConfigStore.h
    src/HyprSocketBridge.cpp
    src/HyprSocketBridge.h
    src/Setting.hpp
    src/SettingsClient.cpp
    src/SettingsClient.h
    src/TypedSettings.cpp
    src/TypedSettings.h
    "${CMAKE_CURRENT_BINARY_DIR}/TypedSettingsSections.cpp"
    "${CMAKE_CURRENT_BINARY_DIR}/TypedSettingsSections.h"
)
set_target_properties(lerp_settings_core PROPERTIES
    OUTPUT_NAME "lerp-settings-core"
    VERSION "${PROJECT_VERSION}"
    SOVERSION 1
)
target_include_directories(lerp_settings_core
    PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
        "${CMAKE_CURRENT_BINARY_DIR}"
)
target_link_libraries(lerp_settings_core PUBLIC settings_core Qt6::Core Qt6::DBus)

# Dedicated headless single-writer settings daemon (zero Qml/Quick/Network/Gui/GIO).
add_executable(lerp-settingsd
    daemon/main.cpp
    daemon/SettingsDaemon.cpp
    daemon/SettingsDaemon.h
)
target_include_directories(lerp-settingsd PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${CMAKE_CURRENT_SOURCE_DIR}/daemon"
    "${CMAKE_CURRENT_BINARY_DIR}"
)
target_link_libraries(lerp-settingsd PRIVATE lerp_settings_core Qt6::Core Qt6::DBus)
set_target_properties(lerp-settingsd PROPERTIES
    BUILD_RPATH "$ORIGIN:$ORIGIN/../lib"
    INSTALL_RPATH "$ORIGIN/../${CMAKE_INSTALL_LIBDIR}"
)

# Crash-isolated async one-way GTK/GSettings(dlopen)/Fontconfig/Qt6ct projection helper.
add_executable(lerp-sync-toolkits
    daemon/sync_toolkits_main.cpp
)
target_include_directories(lerp-sync-toolkits PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${CMAKE_CURRENT_BINARY_DIR}"
)
target_link_libraries(lerp-sync-toolkits PRIVATE Qt6::Core ${CMAKE_DL_LIBS})

# Settings CLI client (`lerp-config-ctl`).
add_executable(lerp-config-ctl
    daemon/lerp_config_ctl.cpp
)
target_include_directories(lerp-config-ctl PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${CMAKE_CURRENT_BINARY_DIR}"
)
target_link_libraries(lerp-config-ctl PRIVATE lerp_settings_core Qt6::Core Qt6::DBus)
set_target_properties(lerp-config-ctl PROPERTIES
    BUILD_RPATH "$ORIGIN:$ORIGIN/../lib"
    INSTALL_RPATH "$ORIGIN/../${CMAKE_INSTALL_LIBDIR}"
)

install(TARGETS lerp_settings_core LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}" COMPONENT Runtime)
install(TARGETS lerp-settingsd lerp-sync-toolkits lerp-config-ctl
        RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}" COMPONENT Runtime)

set(LERP_SETTINGS_PUBLIC_HEADERS
    "${CMAKE_CURRENT_BINARY_DIR}/TypedSettingsSections.h"
    "${CMAKE_CURRENT_BINARY_DIR}/SchemaKeys.h"
    src/Setting.hpp
    src/ReactiveSettings.hpp
    src/TypedSettings.h
    src/SettingsClient.h
    src/ConfigStore.h
    src/Defaults.h
    src/Schema.h
    src/HyprSocketBridge.h
)
install(FILES ${LERP_SETTINGS_PUBLIC_HEADERS}
        DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/lerp/core"
        COMPONENT Runtime)

if(SETTINGSCORE_BUILD_TESTS)
    find_package(Qt6 6.4 REQUIRED COMPONENTS Test)

    add_executable(tst_defaults tests/tst_defaults.cpp)
    target_link_libraries(tst_defaults PRIVATE
        lerp_settings_core
        settings_core
        Qt6::DBus
        Qt6::Test
    )
    target_include_directories(tst_defaults PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
        "${CMAKE_CURRENT_BINARY_DIR}"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests"
    )
    target_compile_definitions(tst_defaults PRIVATE
        SETTINGSCORE_SCHEMA_DIR="${SETTINGSCORE_SCHEMA_DIR}"
        SETTINGSCORE_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
        LERP_SETTINGSD_BIN="$<TARGET_FILE:lerp-settingsd>"
        LERP_CONFIG_CTL_BIN="$<TARGET_FILE:lerp-config-ctl>"
    )
    add_test(NAME tst_defaults COMMAND tst_defaults)
    set_tests_properties(tst_defaults PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
        TIMEOUT 30)

    add_executable(tst_config_store
        tests/tst_config_store.cpp
        daemon/SettingsDaemon.cpp
        daemon/SettingsDaemon.h
    )
    target_link_libraries(tst_config_store PRIVATE
        lerp_settings_core
        settings_core
        Qt6::Core
        Qt6::DBus
        Qt6::Test
    )
    target_include_directories(tst_config_store PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
        "${CMAKE_CURRENT_SOURCE_DIR}/daemon"
        "${CMAKE_CURRENT_BINARY_DIR}"
    )
    target_compile_definitions(tst_config_store PRIVATE
        LERP_CONFIG_CTL_BIN="$<TARGET_FILE:lerp-config-ctl>"
        LERP_SETTINGSD_BIN="$<TARGET_FILE:lerp-settingsd>"
    )
    add_test(NAME tst_config_store COMMAND tst_config_store)
    set_tests_properties(tst_config_store PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
        TIMEOUT 30)

    add_executable(tst_typed_settings tests/tst_typed_settings.cpp)
    target_link_libraries(tst_typed_settings PRIVATE
        lerp_settings_core
        settings_core
        Qt6::Core
        Qt6::DBus
        Qt6::Test
    )
    target_include_directories(tst_typed_settings PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
        "${CMAKE_CURRENT_BINARY_DIR}"
    )
    target_compile_definitions(tst_typed_settings PRIVATE
        LERP_CONFIG_CTL_BIN="$<TARGET_FILE:lerp-config-ctl>"
        LERP_SETTINGSD_BIN="$<TARGET_FILE:lerp-settingsd>"
    )
    add_test(NAME tst_typed_settings COMMAND tst_typed_settings)
    set_tests_properties(tst_typed_settings PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
        TIMEOUT 30)

    find_package(LerpKit 1.0 QUIET)
    if(LerpKit_FOUND)
        add_executable(tst_reactive_settings tests/tst_reactive_settings.cpp)
        target_link_libraries(tst_reactive_settings PRIVATE
            lerp_settings_core
            settings_core
            Lerp::Kit
            Qt6::Core
            Qt6::DBus
            Qt6::Test
        )
        target_include_directories(tst_reactive_settings PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/src"
            "${CMAKE_CURRENT_BINARY_DIR}"
        )
        target_compile_definitions(tst_reactive_settings PRIVATE
            LERP_CONFIG_CTL_BIN="$<TARGET_FILE:lerp-config-ctl>"
            LERP_SETTINGSD_BIN="$<TARGET_FILE:lerp-settingsd>"
        )
        add_test(NAME tst_reactive_settings COMMAND tst_reactive_settings)
        set_tests_properties(tst_reactive_settings PROPERTIES
            ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
            TIMEOUT 30)
    endif()
endif()
