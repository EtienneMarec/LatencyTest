add_executable(latency_tests
    main.cpp
    duelist_test.cpp
    hash_test.cpp
    hit_metrics_test.cpp
    rewind_test.cpp
    claim_test.cpp
    crowd_test.cpp
    messages_test.cpp
    naive_test.cpp
    options_test.cpp
    pace_test.cpp
    peer_link_test.cpp
    network_test.cpp
    prediction_test.cpp
    replay_test.cpp
    rollback_test.cpp
    server_test.cpp
    sim_test.cpp
    snapshot_test.cpp
    stall_test.cpp
    trace_test.cpp
    traffic_test.cpp
    adaptive_test.cpp
    tick_clock_test.cpp
    udp_test.cpp)
target_link_libraries(latency_tests PRIVATE
    latency_bots latency_cli latency_crowd latency_methods latency_net latency_online latency_protocol latency_replay
    latency_sim
    doctest::doctest latency_warnings)
add_test(NAME latency_tests COMMAND latency_tests)
