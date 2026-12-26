# LMAIC framework
target_sources(LMAIC PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src/${LMAIC_PLATFORM}/LMDesktop.cpp)
target_compile_definitions(LMAIC PUBLIC LMAIC_HAS_DESKTOP)
if (WIN32)
    target_link_libraries(LMAIC PRIVATE user32 dwmapi)
else()
    target_sources(LMAIC PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src/linux/LMDesktopWayland.cpp)
endif()

if (LMAIC_BUILD_TESTS)
    add_executable(LMAIC.DesktopTests ${CMAKE_CURRENT_SOURCE_DIR}/tests/${LMAIC_PLATFORM}/LMDesktopTest.cpp)
    target_link_libraries(LMAIC.DesktopTests PRIVATE LMAIC::LMAIC)
    add_test(NAME LMDesktop COMMAND LMAIC.DesktopTests)
endif()
# LMAIC framework
