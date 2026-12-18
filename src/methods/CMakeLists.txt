add_library(latency_methods STATIC
    client.hpp
    naive.cpp naive.hpp
    prediction.cpp prediction.hpp
    rollback.cpp rollback.hpp
    server.cpp server.hpp
    session.cpp session.hpp
    settings.hpp)
target_link_libraries(latency_methods
    PUBLIC latency_net latency_protocol latency_sim
    PRIVATE latency_warnings)
