# Rollback over a real UDP socket. The only code where the game meets the
# operating system's network.
add_library(latency_online STATIC peer_link.cpp peer_link.hpp)
target_link_libraries(latency_online
    PUBLIC latency_methods latency_net latency_protocol latency_sim
    PRIVATE latency_warnings)
