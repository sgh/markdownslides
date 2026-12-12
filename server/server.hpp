#pragma once

#include "deck_source.hpp"

#include <atomic>
#include <string>

namespace ts {

struct ServerOptions {
    std::string bind_address = "0.0.0.0";
    std::string port = "2323";  // telnet; empty disables it
    // GPU viewer protocol; the same as `port` shares that port (connections are told apart by their
    // first bytes), empty disables it, "0" picks a free port.
    std::string gpu_port = "2323";
    std::atomic<int>* bound_gpu_port = nullptr;  // if set, receives the GPU port once listening (-1: failed)
    int max_clients = 64;
    int fps = 30;
};

// Accepts telnet clients and GPU viewers until `shutdown` becomes true. Returns a process exit code.
int run_server(DeckSource& source, const ServerOptions& options, const std::atomic<bool>& shutdown);

}  // namespace ts
