add_library(latency_protocol STATIC messages.cpp messages.hpp snapshot.cpp snapshot.hpp)
target_link_libraries(latency_protocol PUBLIC latency_sim PRIVATE latency_warnings)
