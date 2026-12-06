add_executable(tsog_tests tsog_tests.cpp)
target_link_libraries(tsog_tests PRIVATE tsog_core)
tsog_copy_runtime(tsog_tests)
add_test(NAME tsog_decode_playback COMMAND tsog_tests "${CMAKE_CURRENT_SOURCE_DIR}")
