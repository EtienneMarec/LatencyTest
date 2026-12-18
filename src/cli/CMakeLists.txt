add_library(latency_cli STATIC options.cpp options.hpp)
target_link_libraries(latency_cli PUBLIC latency_net latency_methods PRIVATE latency_warnings)
