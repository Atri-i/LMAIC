# LMAIC framework
target_sources(LMAIC PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src/LMJson.cpp)

if (LMAIC_BUILD_TESTS)
    add_executable(LMAIC.JsonTests ${CMAKE_CURRENT_SOURCE_DIR}/tests/LMJsonTest.cpp)
    target_link_libraries(LMAIC.JsonTests PRIVATE LMAIC::LMAIC)
    add_test(NAME LMJson COMMAND LMAIC.JsonTests)
    add_executable(LMAIC.JsonConvTests ${CMAKE_CURRENT_SOURCE_DIR}/tests/LMJsonConvTest.cpp)
    target_link_libraries(LMAIC.JsonConvTests PRIVATE LMAIC::LMAIC)
    add_test(NAME LMJsonConv COMMAND LMAIC.JsonConvTests)
endif()
# LMAIC framework
