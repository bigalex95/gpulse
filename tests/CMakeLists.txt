file(GLOB_RECURSE GPULSE_TEST_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/*.cpp)

add_executable(gpulse_tests ${GPULSE_TEST_SOURCES})
target_link_libraries(gpulse_tests PRIVATE gpulse_core gpulse_options doctest::doctest)

add_test(NAME gpulse_tests COMMAND gpulse_tests)
