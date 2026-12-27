# LMAIC framework
if (NOT WIN32)
    find_package(PkgConfig QUIET)
    if (PkgConfig_FOUND)
        pkg_check_modules(LMAIC_PULSE QUIET IMPORTED_TARGET libpulse libpulse-simple)
    endif()
endif()

if (WIN32 OR LMAIC_PULSE_FOUND)
    target_sources(LMAIC PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/src/LMAudio.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/src/${LMAIC_PLATFORM}/LMAudio.cpp)
    if (WIN32)
        target_link_libraries(LMAIC PRIVATE ole32)
    else()
        target_link_libraries(LMAIC PRIVATE PkgConfig::LMAIC_PULSE)
    endif()
    target_compile_definitions(LMAIC PUBLIC LMAIC_HAS_AUDIO)

    if (LMAIC_BUILD_TESTS)
        add_executable(LMAIC.AudioTests ${CMAKE_CURRENT_SOURCE_DIR}/tests/LMAudioTest.cpp)
        target_link_libraries(LMAIC.AudioTests PRIVATE LMAIC::LMAIC)
        add_test(NAME LMAudio COMMAND LMAIC.AudioTests)
        if (NOT WIN32)
            add_executable(LMAIC.AudioPlayerTests ${CMAKE_CURRENT_SOURCE_DIR}/tests/linux/LMAudioPlayerTest.cpp)
            target_link_libraries(LMAIC.AudioPlayerTests PRIVATE LMAIC::LMAIC PkgConfig::LMAIC_PULSE)
            add_test(NAME LMAudioPlayer COMMAND LMAIC.AudioPlayerTests)
        endif()
    endif()
else()
    message(STATUS "LMAIC: libpulse / libpulse-simple not found, LMAudio module skipped")
endif()
# LMAIC framework
