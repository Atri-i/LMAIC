# LMAIC framework
target_sources(LMAIC PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src/${LMAIC_PLATFORM}/LMProcess.cpp)

if (LMAIC_BUILD_TESTS)
    add_executable(LMAIC.ProcessTests ${CMAKE_CURRENT_SOURCE_DIR}/tests/${LMAIC_PLATFORM}/LMProcessTest.cpp)
    target_link_libraries(LMAIC.ProcessTests PRIVATE LMAIC::LMAIC $<$<BOOL:${WIN32}>:shell32>)
    add_test(NAME LMProcess COMMAND LMAIC.ProcessTests)
endif()
# LMAIC framework
