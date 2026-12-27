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

option(LERP_GREETER_CORE_ONLY "Build only headless greeter core library and unit tests" OFF)

if(EXISTS "$ENV{HOME}/.local/lib/cmake/LerpKit")
  list(APPEND CMAKE_PREFIX_PATH "$ENV{HOME}/.local")
endif()

if(LERP_GREETER_CORE_ONLY)
  find_package(Qt6 REQUIRED COMPONENTS Core Network DBus Test)
else()
  find_package(Qt6 REQUIRED COMPONENTS Core Gui Quick Network DBus Test)
  find_package(LerpKit REQUIRED)
endif()
find_library(PAM_LIBRARY NAMES pam REQUIRED)

if(NOT LERP_GREETER_CORE_ONLY)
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
endif()

add_library(lerp-greeter-core STATIC
  src/core/GreeterState.hpp
  src/core/GreeterState.cpp
  src/core/GreeterSettings.hpp
  src/core/GreeterSettings.cpp
  src/core/GreeterDiscovery.hpp
  src/core/GreeterDiscovery.cpp
  src/core/GreetdClient.hpp
  src/core/GreetdClient.cpp
  src/lock/PamAuthenticator.hpp
  src/lock/PamAuthenticator.cpp
  src/lock/InstanceLock.hpp
  src/lock/InstanceLock.cpp
)
target_include_directories(lerp-greeter-core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(lerp-greeter-core PUBLIC
  Qt6::Core
  Qt6::Network
  Qt6::DBus
  ${PAM_LIBRARY}
)
if(COMMAND lerp_apply_hardening)
  lerp_apply_hardening(lerp-greeter-core)
endif()

if(NOT LERP_GREETER_CORE_ONLY)
add_library(lerp-greeter-ui OBJECT
  src/core/GreeterController.hpp
  src/core/GreeterController.cpp
  src/ui/GlassClockItem.hpp
  src/ui/GlassClockItem.cpp
  src/ui/GreeterBootstrap.hpp
  src/ui/GreeterBootstrap.cpp
  src/ui/GreeterMenus.hpp
  src/ui/GreeterMenus.cpp
  src/ui/GreeterOsk.hpp
  src/ui/GreeterOsk.cpp
  src/ui/GreeterWindow.hpp
  src/ui/GreeterWindow.cpp
)
target_include_directories(lerp-greeter-ui PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(lerp-greeter-ui PUBLIC
  lerp-greeter-core
  Lerp::Kit
  Qt6::Core
  Qt6::Gui
  Qt6::Quick
  Qt6::Network
  Qt6::DBus
)
lerp_apply_hardening(lerp-greeter-ui)

function(lerp_greeter_add_executable target_name main_src res_name)
  add_executable(${target_name}
    ${main_src}
    $<TARGET_OBJECTS:lerp-greeter-ui>
  )
  qt_add_resources(${target_name} "${res_name}"
    PREFIX "/greeter/shaders"
    BASE "${GEN_SHADER_DIR}"
    FILES ${GREETER_QSB_FILES}
  )
  target_include_directories(${target_name} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
  target_link_libraries(${target_name} PRIVATE
    lerp-greeter-core
    Lerp::Kit
    Qt6::Core
    Qt6::Gui
    Qt6::Quick
    Qt6::Network
    Qt6::DBus
  )
  target_link_options(${target_name} PRIVATE -Wl,--as-needed)
  lerp_apply_hardening(${target_name})
endfunction()

lerp_greeter_add_executable(lerp-greeter src/ui/main.cpp "greeter_shaders")
lerp_greeter_add_executable(lerp-lock src/lock/main_lock.cpp "lock_shaders")
endif()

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
if(COMMAND lerp_apply_hardening)
  lerp_apply_hardening(tst_greeter_core)
endif()
add_test(NAME tst_greeter_core COMMAND tst_greeter_core)

include(GNUInstallDirs)
if(NOT LERP_GREETER_CORE_ONLY)
  install(TARGETS lerp-greeter lerp-lock RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
endif()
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
