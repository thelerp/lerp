cmake_minimum_required(VERSION 3.21)
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/../../VERSION" LERP_ROOT_VERSION)
string(STRIP "${LERP_ROOT_VERSION}" LERP_ROOT_VERSION)
project(LerpDev VERSION "${LERP_ROOT_VERSION}" LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

find_package(Qt6 6.4 REQUIRED COMPONENTS Core DBus Gui Network)
include(GNUInstallDirs)

option(LERPDEV_BUILD_TESTS "Build the lerp-dev and lerp-portal QtTest suites" ON)

add_library(lerp_dev_core STATIC
    bench.cpp
    bench.h
    catalog.cpp
    catalog.h
    check_export.cpp
    check_license.cpp
    check_lua.cpp
    check_motion.cpp
    check_naming.cpp
    check_timer.cpp
    checks.h
    checks_internal.h
    dialog_options.h
    dialog_prompt.cpp
    dialog_prompt.h
    io.cpp
    imageops.cpp
    imageops.h
    io.h
    keybinds.cpp
    keybinds.h
    jsonutil.cpp
    jsonutil.h
    manifest.cpp
    sanitize.cpp
    sanitize.h
    plugin.h
    plugin_cli.cpp
    plugin_internal.h
    plugin_lint.cpp
    plugin_look.cpp
    plugin_manifest.cpp
    plugin_ops.cpp
    plugin_state.cpp
    portal_socket.cpp
    portal_socket.h
    probes.cpp
    probes.h
    repo.cpp
    repo.h
    share_picker.cpp
    share_picker.h
    shortcuts.cpp
    shortcuts.h
    sounds.cpp
    sounds.h
    socket.cpp
    socket.h
    theme.h
    theme_apply.cpp
    theme_cli.cpp
    theme_color.cpp
    theme_internal.h
    theme_loader.cpp
    theme_render.cpp
    theme_wallpaper.cpp
    tone.cpp
    tone.h
    uivisual.cpp
    uivisual.h
    util.cpp
    util.h
    manifest.h
    toml.cpp
    toml.h
)
target_include_directories(lerp_dev_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(lerp_dev_core PUBLIC Qt6::Core Qt6::Gui Qt6::Network ${CMAKE_DL_LIBS})

add_executable(lerp-dev main.cpp)
target_link_libraries(lerp-dev PRIVATE lerp_dev_core)

set(LERP_PORTAL_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../lerp-portal")
add_library(lerp_portal_core STATIC
    "${LERP_PORTAL_DIR}/background.cpp"
    "${LERP_PORTAL_DIR}/background.h"
    "${LERP_PORTAL_DIR}/dbus_bridge.cpp"
    "${LERP_PORTAL_DIR}/dbus_bridge.h"
    "${LERP_PORTAL_DIR}/dbus_xml.h"
    "${LERP_PORTAL_DIR}/keymaps.cpp"
    "${LERP_PORTAL_DIR}/keymaps.h"
    "${LERP_PORTAL_DIR}/portal_backend.cpp"
    "${LERP_PORTAL_DIR}/portal_backend.h"
    "${LERP_PORTAL_DIR}/screensaver.cpp"
    "${LERP_PORTAL_DIR}/screensaver.h"
    "${LERP_PORTAL_DIR}/stores.cpp"
    "${LERP_PORTAL_DIR}/stores.h"
)
target_include_directories(lerp_portal_core PUBLIC "${LERP_PORTAL_DIR}")
# Lean daemon linkage: strictly Core + DBus + Network (no Qt6::Gui).
target_link_libraries(lerp_portal_core PUBLIC Qt6::Core Qt6::DBus Qt6::Network)

add_executable(lerp-portal "${LERP_PORTAL_DIR}/main.cpp")
target_link_libraries(lerp-portal PRIVATE lerp_portal_core)

install(TARGETS lerp-dev lerp-portal RUNTIME DESTINATION "${CMAKE_INSTALL_LIBEXECDIR}/lerp")

list(APPEND CMAKE_PREFIX_PATH "$ENV{HOME}/.local")
find_package(LerpKit QUIET)
if(LerpKit_FOUND)
    add_executable(lerp-dialog-fallback dialog_fallback.cpp dialog_options.h)
    target_compile_features(lerp-dialog-fallback PRIVATE cxx_std_23)
    target_link_libraries(lerp-dialog-fallback PRIVATE Lerp::Kit)
    target_compile_options(lerp-dialog-fallback PRIVATE -Wall -Wextra -O2)
    set_target_properties(lerp-dialog-fallback PROPERTIES
        BUILD_WITH_INSTALL_RPATH ON
        INSTALL_RPATH "$ORIGIN;$ORIGIN/..;$ORIGIN/../lib;$ENV{HOME}/.local/lib;${CMAKE_INSTALL_PREFIX}/${CMAKE_INSTALL_LIBDIR}"
    )
    install(TARGETS lerp-dialog-fallback RUNTIME DESTINATION "${CMAKE_INSTALL_LIBEXECDIR}/lerp")
endif()

if(LERPDEV_BUILD_TESTS)
    enable_testing()
    find_package(Qt6 6.4 REQUIRED COMPONENTS Test)
    add_executable(tst_toml tests/tst_toml.cpp)
    target_link_libraries(tst_toml PRIVATE lerp_dev_core Qt6::Test)
    target_compile_definitions(tst_toml PRIVATE
        LERPDEV_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
    add_test(NAME tst_toml COMMAND tst_toml)
    set_tests_properties(tst_toml PROPERTIES TIMEOUT 30)

    add_executable(tst_portal "${LERP_PORTAL_DIR}/tests/tst_portal.cpp")
    target_link_libraries(tst_portal PRIVATE lerp_portal_core Qt6::Test)
    target_compile_definitions(tst_portal PRIVATE
        LERP_REPO_ROOT="${CMAKE_CURRENT_SOURCE_DIR}/../.."
        LERP_BUILD_DIR="${CMAKE_CURRENT_BINARY_DIR}")
    add_test(NAME tst_portal COMMAND tst_portal)
    set_tests_properties(tst_portal PROPERTIES TIMEOUT 30)
endif()
