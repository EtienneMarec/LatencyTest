#pragma once

#include <span>

namespace app {

// The window for one player of a rollback match over real UDP: see the usage
// text in online.cpp. Returns the process exit code.
int run_online(std::span<const char* const> arguments);

}  // namespace app
