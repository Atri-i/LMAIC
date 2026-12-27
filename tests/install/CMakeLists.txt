# LMAIC framework
cmake_minimum_required(VERSION 3.16)
project(LMAICInstallTest LANGUAGES CXX)

find_package(LMAIC QUIET COMPONENTS NoSuchModule)
if (LMAIC_FOUND)
    message(FATAL_ERROR "a module that is not installed was found")
endif()

string(REPLACE "," ";" MODULES "${MODULES}")
find_package(LMAIC ${VERSION} EXACT REQUIRED COMPONENTS ${MODULES})

add_executable(consumer main.cpp)
target_link_libraries(consumer PRIVATE LMAIC::LMAIC)
foreach(MODULE IN LISTS MODULES)
    target_compile_definitions(consumer PRIVATE USE_${MODULE})
endforeach()

if (NOT MSVC)
    # Every part of the library, so that a forgotten dependency of any module is an error.
    add_executable(whole main.cpp)
    target_link_options(whole PRIVATE "SHELL:-Wl,--whole-archive $<TARGET_FILE:LMAIC::LMAIC> -Wl,--no-whole-archive")
    target_link_libraries(whole PRIVATE LMAIC::LMAIC)
endif()
