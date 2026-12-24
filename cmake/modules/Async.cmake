# LMAIC framework
target_sources(LMAIC PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src/LMEventLoop.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/LMAsync.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/${LMAIC_PLATFORM}/LMWaiter.cpp)
if (WIN32)
    target_link_libraries(LMAIC PRIVATE user32)
endif()

if (LMAIC_BUILD_TESTS)
    foreach(LMAIC_ASYNC_TEST EventLoop Future Signal AsyncStress)
        add_executable(LMAIC.${LMAIC_ASYNC_TEST}Tests ${CMAKE_CURRENT_SOURCE_DIR}/tests/LM${LMAIC_ASYNC_TEST}Test.cpp)
        target_link_libraries(LMAIC.${LMAIC_ASYNC_TEST}Tests PRIVATE LMAIC::LMAIC $<$<BOOL:${WIN32}>:ws2_32>)
        add_test(NAME LM${LMAIC_ASYNC_TEST} COMMAND LMAIC.${LMAIC_ASYNC_TEST}Tests)
    endforeach()
endif()
