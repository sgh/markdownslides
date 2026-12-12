#pragma once

#include "deck_source.hpp"

#include <atomic>
#include <string>

namespace ts {

struct ServerOptions {
    std::string bind_address = "0.0.0.0";
    std::string port = "2323";  // "0" picks a free port
    std::atomic<int>* bound_port = nullptr;  // if set, receives the port once listening (-1: failed)
    int max_clients = 64;
    int fps = 30;
};

// Accepts viewers (telnetslides-view) until `shutdown` becomes true. Returns a process exit code.
int run_server(DeckSource& source, const ServerOptions& options, const std::atomic<bool>& shutdown);

}  // namespace ts
