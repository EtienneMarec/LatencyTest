cmake_minimum_required(VERSION 3.25)
project(LatencyTest LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

include(FetchContent)

# Pinned by commit and checksum, so every machine builds the same sources.
# SYSTEM keeps their warnings out of our build.
FetchContent_Declare(raylib SYSTEM
    URL https://github.com/raysan5/raylib/archive/02566453880e06bec97f5b8160fa6fe1e98397ca.tar.gz # 6.2
    URL_HASH SHA256=46d2b8ab1960480d197d84e6d01620c1d920603c2970169c8964d5e6f7a1085a)
FetchContent_Declare(doctest SYSTEM
    URL https://github.com/doctest/doctest/archive/2d0a9359a60c51affe2a9bebb1be1dca47868151.tar.gz # 2.5.3
    URL_HASH SHA256=e64542c4ea68e9f381ccf6eae924cfdd652567c87c142d76fe92644fb4608149)
FetchContent_MakeAvailable(raylib doctest)

# Our own code compiles without warnings.
add_library(latency_warnings INTERFACE)
if(MSVC)
    target_compile_options(latency_warnings INTERFACE /W4 /WX /permissive-)
else()
    target_compile_options(latency_warnings INTERFACE -Wall -Wextra -Wpedantic -Werror)
endif()

enable_testing()
add_subdirectory(src/sim)
add_subdirectory(src/bench)
add_subdirectory(src/bots)
add_subdirectory(src/replay)
add_subdirectory(src/net)
add_subdirectory(src/protocol)
add_subdirectory(src/methods)
add_subdirectory(src/online)
add_subdirectory(src/cli)
add_subdirectory(src/tools)
add_subdirectory(src/app)
add_subdirectory(tests)
