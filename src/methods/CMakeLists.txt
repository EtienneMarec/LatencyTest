add_library(latency_methods STATIC state_broadcast.cpp state_broadcast.hpp)
target_link_libraries(latency_methods
    PUBLIC latency_net latency_sim
    PRIVATE latency_protocol latency_warnings)
