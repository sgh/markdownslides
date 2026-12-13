#pragma once

#include "deck_source.hpp"

#include <atomic>
#include <string>

namespace mds {

struct ServerOptions {
    std::string bind_address = "0.0.0.0";
    std::string port = "2323";  // "0" picks a free port
    std::atomic<int>* bound_port = nullptr;  // if set, receives the port once listening (-1: failed)
    int max_clients = 64;
    bool shared = false;  // every viewer shows the same slide: a move on one moves them all
};

// Accepts viewers (mdslides-view) until `shutdown` becomes true. Returns a process exit code.
int run_server(DeckSource& source, const ServerOptions& options, const std::atomic<bool>& shutdown);

}  // namespace mds
