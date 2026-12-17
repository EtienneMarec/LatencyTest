add_executable(latency_replay_tool replay_tool.cpp)
target_link_libraries(latency_replay_tool PRIVATE
    latency_bots latency_replay latency_sim latency_warnings)
