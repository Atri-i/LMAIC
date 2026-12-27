# LMAIC framework
cmake_minimum_required(VERSION 3.16)

project(LMAIC VERSION 0.2.1 LANGUAGES CXX
        DESCRIPTION "We don't need a whole browser to get things done")

if (CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set(LMAIC_PLATFORM linux)
elseif (WIN32)
    set(LMAIC_PLATFORM windows)
else()
    message(FATAL_ERROR "LMAIC supports Linux and Windows only")
endif()

find_package(Threads REQUIRED)

add_library(LMAIC STATIC
        src/LMText.cpp
        src/LMFile.cpp
        src/LMBanner.cpp
        src/LMBootScreen.cpp
        src/LMString.cpp
        src/LMLogWriter.cpp
        src/LMLogger.cpp
        src/LMImage.cpp
        src/${LMAIC_PLATFORM}/LMPlatform.cpp
        src/${LMAIC_PLATFORM}/LMFile.cpp
        src/${LMAIC_PLATFORM}/LMHttp.cpp)
add_library(LMAIC::LMAIC ALIAS LMAIC)

include(GNUInstallDirs)
target_include_directories(LMAIC PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
target_compile_features(LMAIC PUBLIC cxx_std_20)
target_include_directories(LMAIC PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/third_party)
if (MSVC)
    target_compile_options(LMAIC PUBLIC /utf-8)
else()
    target_compile_options(LMAIC PRIVATE -ffunction-sections -fdata-sections)
    set_source_files_properties(src/LMImage.cpp PROPERTIES COMPILE_OPTIONS "-Wno-missing-field-initializers;-Wno-unused-function;-Wno-sign-compare;-Wno-unused-parameter;-Wno-implicit-fallthrough")
endif()

find_package(WebP CONFIG QUIET)
if (TARGET WebP::webp)
    target_link_libraries(LMAIC PRIVATE WebP::webp)
    target_compile_definitions(LMAIC PRIVATE LMAIC_HAS_WEBP)
elseif (NOT CMAKE_CROSSCOMPILING)
    find_package(PkgConfig QUIET)
    if (PkgConfig_FOUND)
        pkg_check_modules(LMAIC_WEBP QUIET IMPORTED_TARGET libwebp)
    endif()
    if (LMAIC_WEBP_FOUND)
        target_link_libraries(LMAIC PRIVATE PkgConfig::LMAIC_WEBP)
        target_compile_definitions(LMAIC PRIVATE LMAIC_HAS_WEBP)
    endif()
endif()
target_link_libraries(LMAIC PUBLIC Threads::Threads)
if (WIN32)
    target_compile_definitions(LMAIC PRIVATE _WIN32_WINNT=0x0A00 WINVER=0x0A00 NTDDI_VERSION=0x0A000006 UNICODE _UNICODE)
    target_link_libraries(LMAIC PRIVATE winhttp ws2_32 advapi32)
else()
    find_package(CURL REQUIRED)
    target_link_libraries(LMAIC PRIVATE CURL::libcurl)
    target_link_options(LMAIC INTERFACE "LINKER:--as-needed")
endif()

if (CMAKE_CURRENT_SOURCE_DIR STREQUAL CMAKE_SOURCE_DIR)
    set(LMAIC_TESTS_DEFAULT ON)
    set(LMAIC_INSTALL_DEFAULT ON)
else()
    set(LMAIC_TESTS_DEFAULT OFF)
    set(LMAIC_INSTALL_DEFAULT OFF)
endif()
option(LMAIC_INSTALL "Add install rules for LMAIC" ${LMAIC_INSTALL_DEFAULT})
option(LMAIC_BUILD_TESTS "Build LMAIC self tests" ${LMAIC_TESTS_DEFAULT})

if (LMAIC_BUILD_TESTS)
    enable_testing()
    add_executable(LMAIC.Tests tests/LMLoggerTest.cpp)
    target_link_libraries(LMAIC.Tests PRIVATE LMAIC::LMAIC)
    add_test(NAME LMLogger COMMAND LMAIC.Tests)
    add_executable(LMAIC.StringTests tests/LMStringTest.cpp)
    target_link_libraries(LMAIC.StringTests PRIVATE LMAIC::LMAIC)
    add_test(NAME LMString COMMAND LMAIC.StringTests)

    add_executable(LMAIC.UtilTests tests/LMUtilTest.cpp)
    target_link_libraries(LMAIC.UtilTests PRIVATE LMAIC::LMAIC)
    add_test(NAME LMUtil COMMAND LMAIC.UtilTests)

    add_executable(LMAIC.BannerTests tests/LMBannerTest.cpp)
    target_link_libraries(LMAIC.BannerTests PRIVATE LMAIC::LMAIC)
    add_test(NAME LMBanner COMMAND LMAIC.BannerTests)

    add_executable(LMAIC.BootScreenTests tests/LMBootScreenTest.cpp)
    target_link_libraries(LMAIC.BootScreenTests PRIVATE LMAIC::LMAIC)
    add_test(NAME LMBootScreen COMMAND LMAIC.BootScreenTests)

    add_executable(LMAIC.FileTests tests/LMFileTest.cpp)
    target_link_libraries(LMAIC.FileTests PRIVATE LMAIC::LMAIC)
    add_test(NAME LMFile COMMAND LMAIC.FileTests)

    add_executable(LMAIC.HttpTests tests/LMHttpTest.cpp)
    target_link_libraries(LMAIC.HttpTests PRIVATE LMAIC::LMAIC $<$<BOOL:${WIN32}>:ws2_32>)
    add_test(NAME LMHttp COMMAND LMAIC.HttpTests)
    add_executable(LMAIC.ImageTests tests/LMImageTest.cpp)
    target_link_libraries(LMAIC.ImageTests PRIVATE LMAIC::LMAIC)
    add_test(NAME LMImage COMMAND LMAIC.ImageTests)
endif()
if (CMAKE_CURRENT_SOURCE_DIR STREQUAL CMAKE_SOURCE_DIR)
    set(LMAIC_MODULES_DEFAULT "Json;Process;Async;Audio;Hotkey;Speech;Desktop")
else()
    set(LMAIC_MODULES_DEFAULT "")
endif()
if (NOT DEFINED LMAIC_MODULES)
    set(LMAIC_MODULES "${LMAIC_MODULES_DEFAULT}" CACHE STRING "LMAIC modules from cmake/modules to build")
endif()
set(LMAIC_ENABLED_MODULES ${LMAIC_MODULES})
if ("Desktop" IN_LIST LMAIC_ENABLED_MODULES)
    list(APPEND LMAIC_ENABLED_MODULES Process)
endif()
if (NOT WIN32 AND ("Desktop" IN_LIST LMAIC_ENABLED_MODULES OR "Hotkey" IN_LIST LMAIC_ENABLED_MODULES))
    list(APPEND LMAIC_ENABLED_MODULES Json)
endif()
list(REMOVE_DUPLICATES LMAIC_ENABLED_MODULES)
foreach(LMAIC_MODULE IN LISTS LMAIC_ENABLED_MODULES)
    if (NOT LMAIC_MODULE MATCHES "^(Json|Process|Async|Audio|Hotkey|Speech|Desktop)$")
        message(FATAL_ERROR "Unknown LMAIC module: ${LMAIC_MODULE}")
    endif()
    include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/modules/${LMAIC_MODULE}.cmake)
endforeach()
if (LMAIC_BUILD_TESTS AND "Json" IN_LIST LMAIC_ENABLED_MODULES)
    add_executable(LMAIC.ExceptionTests tests/LMExceptionTest.cpp)
    target_link_libraries(LMAIC.ExceptionTests PRIVATE LMAIC::LMAIC)
    add_test(NAME LMException COMMAND LMAIC.ExceptionTests)
endif()
list(JOIN LMAIC_ENABLED_MODULES " " LMAIC_MODULES_JOINED)
set_source_files_properties(src/LMBanner.cpp PROPERTIES COMPILE_DEFINITIONS
        "LMAIC_VERSION_STRING=\"${PROJECT_VERSION}\";LMAIC_MODULES_STRING=\"${LMAIC_MODULES_JOINED}\"")
if (LMAIC_INSTALL)
    include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/Install.cmake)
endif()

# LMAIC framework
