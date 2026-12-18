#pragma once

namespace methods {

// What can be tuned in a method, the network aside.
struct Settings {
    // How long the server keeps inputs before playing them, in ticks. See
    // Server.
    int buffer_ticks = 2;
};

}  // namespace methods
