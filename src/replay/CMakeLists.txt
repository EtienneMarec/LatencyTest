add_library(latency_replay STATIC replay.cpp replay.hpp)
target_link_libraries(latency_replay PUBLIC latency_sim PRIVATE latency_protocol latency_warnings)
