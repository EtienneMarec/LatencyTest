add_executable(latency_tests main.cpp sim_test.cpp)
target_link_libraries(latency_tests PRIVATE latency_sim doctest::doctest latency_warnings)
add_test(NAME latency_tests COMMAND latency_tests)
