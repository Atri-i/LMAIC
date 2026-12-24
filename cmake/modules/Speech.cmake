# LMAIC framework
target_sources(LMAIC PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src/LMSpeech.cpp)
target_link_libraries(LMAIC PRIVATE ${CMAKE_DL_LIBS})

if (LMAIC_BUILD_TESTS)
    add_executable(LMAIC.SpeechTests ${CMAKE_CURRENT_SOURCE_DIR}/tests/LMSpeechTest.cpp)
    target_link_libraries(LMAIC.SpeechTests PRIVATE LMAIC::LMAIC)
    add_test(NAME LMSpeech COMMAND LMAIC.SpeechTests)
endif()
# LMAIC framework
