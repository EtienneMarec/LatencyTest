# Moves bytes. Knows nothing about the game.
add_library(latency_net STATIC
    impairment.cpp impairment.hpp
    simulated_network.cpp simulated_network.hpp
    transport.hpp
    udp_transport.cpp udp_transport.hpp)
target_include_directories(latency_net PUBLIC ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(latency_net PRIVATE latency_warnings ws2_32)
