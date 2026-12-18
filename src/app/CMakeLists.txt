add_executable(latency_app main.cpp tick_clock.hpp view.cpp view.hpp)
target_link_libraries(latency_app PRIVATE
    latency_bots latency_cli latency_methods latency_replay latency_sim raylib latency_warnings)
