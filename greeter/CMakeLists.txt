cmake_minimum_required(VERSION 3.24)
project(lerp-greeter VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_BUILD_WITH_INSTALL_RPATH ON)
set(CMAKE_INSTALL_RPATH_USE_LINK_PATH ON)

if(EXISTS "$ENV{HOME}/.local/lib/cmake/LerpKit")
  list(APPEND CMAKE_PREFIX_PATH "$ENV{HOME}/.local")
endif()

find_package(Qt6 REQUIRED COMPONENTS Core Gui Quick Network DBus Test)
find_package(LerpKit REQUIRED)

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
  src/ui/GreeterMenus.hpp
  src/ui/GreeterMenus.cpp
  src/ui/GreeterOsk.hpp
  src/ui/GreeterOsk.cpp
  src/ui/GreeterWindow.hpp
  src/ui/GreeterWindow.cpp
  src/ui/main.cpp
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
