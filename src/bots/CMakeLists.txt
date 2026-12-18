add_library(latency_bots STATIC aimer.cpp aimer.hpp duelist.cpp duelist.hpp random_inputs.cpp random_inputs.hpp)
target_link_libraries(latency_bots PUBLIC latency_sim PRIVATE latency_warnings)
