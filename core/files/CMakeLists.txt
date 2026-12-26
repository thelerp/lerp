cmake_minimum_required(VERSION 3.21)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    file(READ "${CMAKE_CURRENT_SOURCE_DIR}/../../VERSION" LERP_ROOT_VERSION)
    string(STRIP "${LERP_ROOT_VERSION}" LERP_ROOT_VERSION)
    project(LerpFiles VERSION "${LERP_ROOT_VERSION}" LANGUAGES C CXX)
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
    option(SETTINGSCORE_BUILD_TESTS "Build the LerpFiles QtTest suites" ON)
    if(SETTINGSCORE_BUILD_TESTS)
        enable_testing()
    endif()
    add_library(lerp_core_common INTERFACE)
    target_include_directories(lerp_core_common INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/../common")
endif()

find_package(Qt6 6.4 REQUIRED COMPONENTS Core Gui)
find_package(ZLIB REQUIRED)
qt_standard_project_setup(REQUIRES 6.4)

add_library(files_common OBJECT
    src/FileUtils.cpp
    src/FileUtils.h
    src/ThemeIconCache.cpp
    src/ThemeIconCache.h
)
target_include_directories(files_common PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(files_common PUBLIC Qt6::Core Qt6::Gui lerp_core_common)

add_library(clear_icon OBJECT
    src/ClearIconBuilder.cpp
    src/ClearIconBuilder.h
    src/clear/ClearIconRenderer.cpp
    src/clear/ClearIconRenderer.h
    src/clear/ClearThemeDiscovery.cpp
    src/clear/ClearThemeDiscovery.h
    src/clear/IconLayerSplitter.cpp
    src/clear/IconLayerSplitter.h
    src/clear/IconMaskOps.cpp
    src/clear/IconMaskOps.h
    src/clear/SvgLayerTree.cpp
    src/clear/SvgLayerTree.h
)
target_include_directories(clear_icon PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(clear_icon PUBLIC Qt6::Core Qt6::Gui lerp_core_common)

# Headless native files / desktop-entry / icon-cache shared library (zero QML).
add_library(lerp_files_core SHARED
    src/PathInfo.cpp
    src/PathInfo.h
    src/ThumbnailService.cpp
    src/ThumbnailService.h
    src/Thumbnails.cpp
    src/Thumbnails.h
    src/DesktopFiles.cpp
    src/DesktopFiles.h
    src/XdgDirs.cpp
    src/XdgDirs.h
    src/Trash.cpp
    src/Trash.h
    src/AtomicFile.cpp
    src/AtomicFile.h
    src/IconCache.cpp
    src/IconCache.h
)
set_target_properties(lerp_files_core PROPERTIES
    OUTPUT_NAME "lerp-files-core"
    VERSION "${PROJECT_VERSION}"
    SOVERSION 1
)
target_include_directories(lerp_files_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(lerp_files_core
    PUBLIC Qt6::Core Qt6::Gui
    PRIVATE files_common lerp_core_common ZLIB::ZLIB
)
install(TARGETS lerp_files_core LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}" COMPONENT Runtime)

add_executable(lerp-icon-cache
    src/iconcache_main.cpp
)
target_include_directories(lerp-icon-cache PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(lerp-icon-cache PRIVATE files_common clear_icon Qt6::Core Qt6::Gui)
install(TARGETS lerp-icon-cache RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}" COMPONENT Runtime)

set(LERP_FILES_PUBLIC_HEADERS
    src/DesktopFiles.h
    src/IconCache.h
    src/XdgDirs.h
    src/FileUtils.h
    src/ThemeIconCache.h
    src/AtomicFile.h
    src/PathInfo.h
    src/Thumbnails.h
    src/ThumbnailService.h
    src/Trash.h
)
install(FILES ${LERP_FILES_PUBLIC_HEADERS}
        DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/lerp/core"
        COMPONENT Runtime)

if(SETTINGSCORE_BUILD_TESTS)
    find_package(Qt6 6.4 REQUIRED COMPONENTS Test)

    add_executable(tst_pathinfo tests/tst_pathinfo.cpp)
    target_link_libraries(tst_pathinfo PRIVATE lerp_files_core Qt6::Gui Qt6::Test)
    target_include_directories(tst_pathinfo PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    add_test(NAME tst_pathinfo COMMAND tst_pathinfo)
    set_tests_properties(tst_pathinfo PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
        TIMEOUT 30)

    add_executable(tst_thumbnails tests/tst_thumbnails.cpp)
    target_link_libraries(tst_thumbnails PRIVATE lerp_files_core Qt6::Gui Qt6::Test)
    target_include_directories(tst_thumbnails PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    target_compile_definitions(tst_thumbnails PRIVATE
        SETTINGSCORE_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
    add_test(NAME tst_thumbnails COMMAND tst_thumbnails)
    set_tests_properties(tst_thumbnails PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
        TIMEOUT 120)

    add_executable(tst_iconcache tests/tst_iconcache.cpp)
    target_link_libraries(tst_iconcache PRIVATE lerp_files_core files_common clear_icon Qt6::Gui Qt6::Test)
    target_include_directories(tst_iconcache PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    target_compile_definitions(tst_iconcache PRIVATE
        LERP_ICON_CACHE_BIN="$<TARGET_FILE:lerp-icon-cache>")
    add_dependencies(tst_iconcache lerp-icon-cache)
    add_test(NAME tst_iconcache COMMAND tst_iconcache)
    set_tests_properties(tst_iconcache PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
        TIMEOUT 60)

    add_executable(tst_desktop_files tests/tst_desktop_files.cpp)
    target_link_libraries(tst_desktop_files PRIVATE lerp_files_core files_common Qt6::Gui Qt6::Test)
    target_include_directories(tst_desktop_files PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    add_test(NAME tst_desktop_files COMMAND tst_desktop_files)
    set_tests_properties(tst_desktop_files PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
        TIMEOUT 30)
endif()
