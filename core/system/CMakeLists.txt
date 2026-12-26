cmake_minimum_required(VERSION 3.21)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    file(READ "${CMAKE_CURRENT_SOURCE_DIR}/../../VERSION" LERP_ROOT_VERSION)
    string(STRIP "${LERP_ROOT_VERSION}" LERP_ROOT_VERSION)
    project(LerpSystem VERSION "${LERP_ROOT_VERSION}" LANGUAGES C CXX)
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
    option(SETTINGSCORE_BUILD_TESTS "Build the LerpSystem QtTest suites" ON)
    option(SETTINGSCORE_INSTALL_SYSHELPER "Install lerp-syshelper D-Bus and Polkit files" OFF)
    if(SETTINGSCORE_BUILD_TESTS)
        enable_testing()
    endif()
    add_library(lerp_core_common INTERFACE)
    target_include_directories(lerp_core_common INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/../common")
endif()

find_package(Qt6 6.4 REQUIRED COMPONENTS Core Gui Network DBus)
qt_standard_project_setup(REQUIRES 6.4)

find_package(PkgConfig QUIET)
if(PkgConfig_FOUND)
    pkg_check_modules(WAYLAND_CLIENT QUIET IMPORTED_TARGET wayland-client)
    pkg_check_modules(GIO QUIET IMPORTED_TARGET gio-2.0)
    pkg_check_modules(GIO_UNIX QUIET IMPORTED_TARGET gio-unix-2.0)
    pkg_check_modules(LIBPULSE QUIET IMPORTED_TARGET libpulse)
    pkg_check_modules(CUPS QUIET IMPORTED_TARGET cups)
    pkg_check_modules(SANE QUIET IMPORTED_TARGET sane-backends)
    pkg_check_modules(ALPM QUIET IMPORTED_TARGET libalpm)
    pkg_check_modules(FLATPAK QUIET IMPORTED_TARGET flatpak)
    pkg_check_modules(AVCODEC QUIET IMPORTED_TARGET libavcodec libavutil)
endif()
find_program(WAYLAND_SCANNER wayland-scanner)

set(DATA_CONTROL_PROTO_SOURCES)
if(TARGET PkgConfig::WAYLAND_CLIENT AND WAYLAND_SCANNER)
    foreach(_proto IN ITEMS ext-data-control-v1 wlr-data-control-unstable-v1)
        set(_xml "${CMAKE_CURRENT_SOURCE_DIR}/protocols/${_proto}.xml")
        set(_hdr "${CMAKE_CURRENT_BINARY_DIR}/${_proto}-client-protocol.h")
        set(_src "${CMAKE_CURRENT_BINARY_DIR}/${_proto}-protocol.c")
        add_custom_command(
            OUTPUT "${_hdr}"
            COMMAND "${WAYLAND_SCANNER}" client-header "${_xml}" "${_hdr}"
            DEPENDS "${_xml}"
            VERBATIM
        )
        add_custom_command(
            OUTPUT "${_src}"
            COMMAND "${WAYLAND_SCANNER}" private-code "${_xml}" "${_src}"
            DEPENDS "${_xml}"
            VERBATIM
        )
        list(APPEND DATA_CONTROL_PROTO_SOURCES "${_hdr}" "${_src}")
    endforeach()
endif()

# Native system & hardware core library (no QML/Quick).
add_library(lerp_system_core SHARED
    src/AsyncTask.h
    src/PortalSettings.cpp
    src/PortalSettings.h
    src/PortalDialogs.cpp
    src/PortalDialogs.h
    src/Brightness.cpp
    src/Brightness.h
    src/CapsLock.cpp
    src/CapsLock.h
    src/SystemInhibitor.cpp
    src/SystemInhibitor.h
    src/HyprlandRequest.cpp
    src/HyprlandRequest.h
    src/NetworkHelpers.cpp
    src/NetworkHelpers.h
    src/ProcessInfo.cpp
    src/ProcessInfo.h
    src/DBusHelpers.h
    src/DlopenHelpers.h
    src/HyprIpcHelpers.h
    src/GSettingsBridge.cpp
    src/GSettingsBridge.h
    src/SystemInfo.cpp
    src/SystemInfo.h
    src/AudioBridge.cpp
    src/AudioBridge.h
    src/ClipboardBridge.cpp
    src/ClipboardBridge.h
    src/ClipboardStorage.cpp
    src/ClipboardStorage.h
    src/ClipboardWayland.cpp
    src/ClipboardWayland.h
    src/EmojiData.cpp
    src/EmojiData.h
    src/UDisks2Bridge.cpp
    src/UDisks2Bridge.h
    src/ImeBridge.cpp
    src/ImeBridge.h
    src/RecorderBridge.cpp
    src/RecorderBridge.h
    ${DATA_CONTROL_PROTO_SOURCES}
)
set_target_properties(lerp_system_core PROPERTIES
    OUTPUT_NAME "lerp-system-core"
    VERSION "${PROJECT_VERSION}"
    SOVERSION 1
)
target_include_directories(lerp_system_core
    PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src"
    PRIVATE "${CMAKE_CURRENT_BINARY_DIR}"
)
target_link_libraries(lerp_system_core
    PUBLIC Qt6::Core Qt6::DBus
    PRIVATE lerp_core_common Qt6::Gui Qt6::Network ${CMAKE_DL_LIBS}
)
if(TARGET PkgConfig::WAYLAND_CLIENT)
    target_compile_definitions(lerp_system_core PRIVATE LERP_HAVE_WAYLAND_CLIENT=1)
    target_link_libraries(lerp_system_core PRIVATE PkgConfig::WAYLAND_CLIENT)
endif()
if(TARGET PkgConfig::GIO)
    target_compile_definitions(lerp_system_core PRIVATE LERP_HAVE_GIO=1)
    target_link_libraries(lerp_system_core PRIVATE PkgConfig::GIO)
endif()
if(TARGET PkgConfig::GIO_UNIX)
    target_compile_definitions(lerp_system_core PRIVATE LERP_HAVE_GIO_UNIX=1)
    target_link_libraries(lerp_system_core PRIVATE PkgConfig::GIO_UNIX)
endif()
if(TARGET PkgConfig::LIBPULSE)
    target_compile_definitions(lerp_system_core PRIVATE LERP_HAVE_PULSE=1)
    target_link_libraries(lerp_system_core PRIVATE PkgConfig::LIBPULSE)
endif()
if(AVCODEC_FOUND)
    target_compile_definitions(lerp_system_core PRIVATE LERP_HAVE_AVCODEC=1)
    target_include_directories(lerp_system_core PRIVATE ${AVCODEC_INCLUDE_DIRS})
endif()
if(DATA_CONTROL_PROTO_SOURCES)
    target_compile_definitions(lerp_system_core PRIVATE LERP_HAVE_DATA_CONTROL=1)
endif()

add_library(lerp_system_bridges SHARED
    src/SystemdBridge.cpp
    src/SystemdBridge.h
    src/AccountsBridge.cpp
    src/AccountsBridge.h
    src/NetworkBridge.cpp
    src/NetworkBridge.h
    src/NmDBus.cpp
    src/NmDBus_internal.h
    src/NmQueries.cpp
    src/NmQueries_internal.h
    src/BluetoothBridge.cpp
    src/BluetoothBridge.h
    src/SecurityBridge.cpp
    src/SecurityBridge.h
    src/SecurityInternal.cpp
    src/SecurityInternal.h
    src/FirewallBridge.cpp
    src/FirewallBridge.h
    src/PowerBridge.cpp
    src/PowerBridge.h
    src/PrintersBridge.cpp
    src/PrintersBridge.h
    src/A11yBridge.cpp
    src/A11yBridge.h
    src/UpdatesBridge.cpp
    src/UpdatesBridge.h
    src/ShortcutsBridge.cpp
    src/ShortcutsBridge.h
    src/PluginScanner.cpp
    src/PluginScanner.h
)
set_target_properties(lerp_system_bridges PROPERTIES
    OUTPUT_NAME "lerp-system-bridges"
    VERSION "${PROJECT_VERSION}"
    SOVERSION 1
    BUILD_RPATH "$ORIGIN"
    INSTALL_RPATH "$ORIGIN"
)
target_include_directories(lerp_system_bridges
    PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src"
    PRIVATE "${CMAKE_CURRENT_BINARY_DIR}"
)
target_link_libraries(lerp_system_bridges
    PUBLIC lerp_system_core
    PRIVATE lerp_core_common Qt6::Core Qt6::Gui Qt6::DBus Qt6::Network ${CMAKE_DL_LIBS}
)
if(TARGET PkgConfig::GIO)
    target_compile_definitions(lerp_system_bridges PRIVATE LERP_HAVE_GIO=1)
    target_link_libraries(lerp_system_bridges PRIVATE PkgConfig::GIO)
endif()
if(CUPS_FOUND)
    target_compile_definitions(lerp_system_bridges PRIVATE LERP_HAVE_CUPS=1)
    target_include_directories(lerp_system_bridges PRIVATE ${CUPS_INCLUDE_DIRS})
endif()
if(SANE_FOUND)
    target_compile_definitions(lerp_system_bridges PRIVATE LERP_HAVE_SANE=1)
    target_include_directories(lerp_system_bridges PRIVATE ${SANE_INCLUDE_DIRS})
endif()
if(ALPM_FOUND)
    target_compile_definitions(lerp_system_bridges PRIVATE LERP_HAVE_ALPM=1)
    target_include_directories(lerp_system_bridges PRIVATE ${ALPM_INCLUDE_DIRS})
endif()
if(FLATPAK_FOUND)
    target_compile_definitions(lerp_system_bridges PRIVATE LERP_HAVE_FLATPAK=1)
    target_include_directories(lerp_system_bridges PRIVATE ${FLATPAK_INCLUDE_DIRS})
endif()

install(TARGETS lerp_system_core lerp_system_bridges
        LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}" COMPONENT Runtime)

set(LERP_SYSTEM_PUBLIC_HEADERS
    src/AsyncTask.h
    src/SystemTypes.hpp
    src/PortalSettings.h
    src/PortalDialogs.h
    src/Brightness.h
    src/CapsLock.h
    src/SystemInhibitor.h
    src/HyprlandRequest.h
    src/NetworkHelpers.h
    src/ProcessInfo.h
    src/GSettingsBridge.h
    src/SystemInfo.h
    src/AudioBridge.h
    src/ClipboardBridge.h
    src/EmojiData.h
    src/UDisks2Bridge.h
    src/ImeBridge.h
    src/RecorderBridge.h
    src/SystemdBridge.h
    src/AccountsBridge.h
    src/NetworkBridge.h
    src/BluetoothBridge.h
    src/SecurityBridge.h
    src/FirewallBridge.h
    src/PowerBridge.h
    src/PrintersBridge.h
    src/A11yBridge.h
    src/UpdatesBridge.h
    src/ShortcutsBridge.h
    src/PluginScanner.h
)
install(FILES ${LERP_SYSTEM_PUBLIC_HEADERS}
        DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/lerp/core"
        COMPONENT Runtime)

add_executable(lerp-syshelper
    syshelper/main.cpp
    syshelper/SysHelper.cpp
    syshelper/SysHelper.h
)
target_include_directories(lerp-syshelper PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/syshelper")
target_link_libraries(lerp-syshelper PRIVATE Qt6::Core Qt6::DBus)
set(LERP_SYSHELPER_EXEC "/usr/libexec/lerp-syshelper" CACHE STRING "Installed path for lerp-syshelper")
configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/syshelper/org.lerp.SysHelper.service.in"
    "${CMAKE_CURRENT_BINARY_DIR}/org.lerp.SysHelper.service"
    @ONLY)

if(SETTINGSCORE_INSTALL_SYSHELPER)
    install(TARGETS lerp-syshelper
        RUNTIME DESTINATION "${CMAKE_INSTALL_LIBEXECDIR}")
    install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/syshelper/org.lerp.SysHelper.conf"
        DESTINATION "${CMAKE_INSTALL_DATADIR}/dbus-1/system.d"
        PERMISSIONS OWNER_READ OWNER_WRITE GROUP_READ WORLD_READ)
    install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/syshelper/org.lerp.syshelper.policy"
        DESTINATION "${CMAKE_INSTALL_DATADIR}/polkit-1/actions"
        PERMISSIONS OWNER_READ OWNER_WRITE GROUP_READ WORLD_READ)

    set(_syshelper_exec_saved "${LERP_SYSHELPER_EXEC}")
    set(LERP_SYSHELPER_EXEC "${CMAKE_INSTALL_FULL_LIBEXECDIR}/lerp-syshelper")
    configure_file(
        "${CMAKE_CURRENT_SOURCE_DIR}/syshelper/org.lerp.SysHelper.service.in"
        "${CMAKE_CURRENT_BINARY_DIR}/syshelper-install/org.lerp.SysHelper.service"
        @ONLY)
    set(LERP_SYSHELPER_EXEC "${_syshelper_exec_saved}")
    unset(_syshelper_exec_saved)

    install(FILES "${CMAKE_CURRENT_BINARY_DIR}/syshelper-install/org.lerp.SysHelper.service"
        DESTINATION "${CMAKE_INSTALL_DATADIR}/dbus-1/system-services"
        PERMISSIONS OWNER_READ OWNER_WRITE GROUP_READ WORLD_READ)
endif()

if(SETTINGSCORE_BUILD_TESTS)
    find_package(Qt6 6.4 REQUIRED COMPONENTS Test)

    add_executable(tst_system_types tests/tst_system_types.cpp)
    target_link_libraries(tst_system_types PRIVATE lerp_system_bridges lerp_system_core Qt6::Test)
    target_include_directories(tst_system_types PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    add_test(NAME tst_system_types COMMAND tst_system_types)
    set_tests_properties(tst_system_types PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
        TIMEOUT 30)

    add_executable(tst_pluginscan tests/tst_pluginscan.cpp)
    target_link_libraries(tst_pluginscan PRIVATE lerp_system_bridges Qt6::Test)
    target_include_directories(tst_pluginscan PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    add_test(NAME tst_pluginscan COMMAND tst_pluginscan)
    set_tests_properties(tst_pluginscan PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
        TIMEOUT 30)

    set(SETTINGSCORE_SYSTEM_TESTS
        tst_system_core
        tst_system_platform
        tst_system_security
        tst_system_devices
        tst_system_async
    )

    foreach(test IN LISTS SETTINGSCORE_SYSTEM_TESTS)
        add_executable(${test}
            tests/${test}.cpp
            tests/tst_system_common.h
            syshelper/SysHelper.cpp
            syshelper/SysHelper.h
        )
        target_link_libraries(${test} PRIVATE
            lerp_system_bridges
            lerp_system_core
            lerp_core_common
            Qt6::Gui
            Qt6::DBus
            Qt6::Network
            Qt6::Test
        )
        target_include_directories(${test} PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/src"
            "${CMAKE_CURRENT_SOURCE_DIR}/syshelper"
        )
        add_test(NAME ${test} COMMAND ${test})
        set_tests_properties(${test} PROPERTIES
            ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
            TIMEOUT 45)
    endforeach()
endif()
