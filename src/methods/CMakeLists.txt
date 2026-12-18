add_library(latency_methods STATIC naive.cpp naive.hpp server.cpp server.hpp settings.hpp)
target_link_libraries(latency_methods
    PUBLIC latency_net latency_protocol latency_sim
    PRIVATE latency_warnings)
