add_executable(latency_tests
    main.cpp
    hash_test.cpp
    network_test.cpp
    replay_test.cpp
    sim_test.cpp
    tick_clock_test.cpp)
target_link_libraries(latency_tests PRIVATE
    latency_bots latency_net latency_replay latency_sim
    doctest::doctest latency_warnings)
add_test(NAME latency_tests COMMAND latency_tests)
