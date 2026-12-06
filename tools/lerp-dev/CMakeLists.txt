cmake_minimum_required(VERSION 3.21)
project(LerpDev VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

find_package(Qt6 6.4 REQUIRED COMPONENTS Core Gui Network)

option(LERPDEV_BUILD_TESTS "Build the lerp-dev QtTest suite" ON)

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
    repo.cpp
    repo.h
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
target_link_libraries(lerp_dev_core PUBLIC Qt6::Core Qt6::Gui Qt6::Network)

add_executable(lerp-dev main.cpp)
target_link_libraries(lerp-dev PRIVATE lerp_dev_core)

install(TARGETS lerp-dev RUNTIME DESTINATION libexec/lerp)

if(LERPDEV_BUILD_TESTS)
    enable_testing()
    find_package(Qt6 6.4 REQUIRED COMPONENTS Test)
    add_executable(tst_toml tests/tst_toml.cpp)
    target_link_libraries(tst_toml PRIVATE lerp_dev_core Qt6::Test)
    target_compile_definitions(tst_toml PRIVATE
        LERPDEV_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
    add_test(NAME tst_toml COMMAND tst_toml)
    set_tests_properties(tst_toml PROPERTIES TIMEOUT 30)
endif()
