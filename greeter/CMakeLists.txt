cmake_minimum_required(VERSION 3.24)
project(lerp-greeter VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_BUILD_WITH_INSTALL_RPATH ON)
set(CMAKE_INSTALL_RPATH "$ORIGIN/../lib")
set(CMAKE_INSTALL_RPATH_USE_LINK_PATH OFF)

if(EXISTS "$ENV{HOME}/.local/lib/cmake/LerpKit")
  list(APPEND CMAKE_PREFIX_PATH "$ENV{HOME}/.local")
endif()

find_package(Qt6 REQUIRED COMPONENTS Core Gui Quick Network DBus Test)
find_package(LerpKit REQUIRED)

find_program(QT6_QSB qsb
  HINTS
    "${QT6_INSTALL_PREFIX}/bin"
    "${QT6_INSTALL_PREFIX}/lib/qt6/bin"
    /usr/lib/qt6/bin
    /usr/lib64/qt6/bin
    /usr/libexec/qt6
  REQUIRED
)

set(GEN_SHADER_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated/shaders")
file(MAKE_DIRECTORY "${GEN_SHADER_DIR}")
set(GREETER_QSB_FILES "")
foreach(_sh IN ITEMS glass_text scrim)
  set(_v_in  "${CMAKE_CURRENT_SOURCE_DIR}/src/shaders/${_sh}.vert")
  set(_f_in  "${CMAKE_CURRENT_SOURCE_DIR}/src/shaders/${_sh}.frag")
  set(_v_out "${GEN_SHADER_DIR}/${_sh}.vert.qsb")
  set(_f_out "${GEN_SHADER_DIR}/${_sh}.frag.qsb")
  add_custom_command(
    OUTPUT "${_v_out}"
    COMMAND "${QT6_QSB}" --glsl "150,300 es" --hlsl 50 --msl 12 --batchable -o "${_v_out}" "${_v_in}"
    DEPENDS "${_v_in}"
    COMMENT "qsb: compiling ${_sh}.vert -> ${_sh}.vert.qsb"
  )
  add_custom_command(
    OUTPUT "${_f_out}"
    COMMAND "${QT6_QSB}" --glsl "150,300 es" --hlsl 50 --msl 12 -o "${_f_out}" "${_f_in}"
    DEPENDS "${_f_in}"
    COMMENT "qsb: compiling ${_sh}.frag -> ${_sh}.frag.qsb"
  )
  list(APPEND GREETER_QSB_FILES "${_v_out}" "${_f_out}")
endforeach()

add_library(lerp-greeter-core STATIC
  src/core/GreeterState.hpp
  src/core/GreeterState.cpp
  src/core/GreeterSettings.hpp
  src/core/GreeterSettings.cpp
  src/core/GreeterDiscovery.hpp
  src/core/GreeterDiscovery.cpp
  src/core/GreetdClient.hpp
  src/core/GreetdClient.cpp
)
target_include_directories(lerp-greeter-core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(lerp-greeter-core PUBLIC
  Qt6::Core
  Qt6::Network
  Qt6::DBus
)
lerp_apply_hardening(lerp-greeter-core)

add_executable(lerp-greeter
  src/core/GreeterController.hpp
  src/core/GreeterController.cpp
  src/ui/GlassClockItem.hpp
  src/ui/GlassClockItem.cpp
  src/ui/GreeterMenus.hpp
  src/ui/GreeterMenus.cpp
  src/ui/GreeterOsk.hpp
  src/ui/GreeterOsk.cpp
  src/ui/GreeterWindow.hpp
  src/ui/GreeterWindow.cpp
  src/ui/main.cpp
)
qt_add_resources(lerp-greeter "greeter_shaders"
  PREFIX "/greeter/shaders"
  BASE "${GEN_SHADER_DIR}"
  FILES ${GREETER_QSB_FILES}
)
target_include_directories(lerp-greeter PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(lerp-greeter PRIVATE
  lerp-greeter-core
  Lerp::Kit
  Qt6::Core
  Qt6::Gui
  Qt6::Quick
  Qt6::Network
  Qt6::DBus
)
target_link_options(lerp-greeter PRIVATE -Wl,--as-needed)
lerp_apply_hardening(lerp-greeter)

enable_testing()

add_executable(tst_greeter_core
  tests/tst_greeter_core.cpp
)
target_include_directories(tst_greeter_core PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(tst_greeter_core PRIVATE
  lerp-greeter-core
  Qt6::Core
  Qt6::Network
  Qt6::DBus
  Qt6::Test
)
lerp_apply_hardening(tst_greeter_core)
add_test(NAME tst_greeter_core COMMAND tst_greeter_core)

include(GNUInstallDirs)
install(TARGETS lerp-greeter RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
install(PROGRAMS
  bin/lerp-greeter-session
  bin/lerp-greeter-run
  bin/lerp-greeter-sync
  DESTINATION "${CMAKE_INSTALL_BINDIR}"
)
install(FILES
  config/hyprland.lua
  DESTINATION "${CMAKE_INSTALL_DATADIR}/lerp-greeter"
)
