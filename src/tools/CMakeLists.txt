add_executable(latency_replay_tool replay_tool.cpp)
target_link_libraries(latency_replay_tool PRIVATE
    latency_bots latency_replay latency_sim latency_warnings)

add_executable(latency_network_tool network_tool.cpp)
target_link_libraries(latency_network_tool PRIVATE
    latency_cli latency_net latency_sim latency_warnings)

add_executable(latency_delay_tool delay_tool.cpp)
target_link_libraries(latency_delay_tool PRIVATE
    latency_bots latency_cli latency_methods latency_sim latency_warnings)

add_executable(latency_peer peer_tool.cpp)
target_link_libraries(latency_peer PRIVATE
    latency_bots latency_cli latency_online latency_warnings winmm)

add_executable(latency_bench bench_tool.cpp)
target_link_libraries(latency_bench PRIVATE
    latency_bots latency_crowd latency_methods latency_sim latency_warnings)

add_executable(latency_hit_tool hit_tool.cpp)
target_link_libraries(latency_hit_tool PRIVATE
    latency_bots latency_cli latency_methods latency_sim latency_warnings)
