#pragma once

#include "deck_source.hpp"
#include "input.hpp"
#include "presenter.hpp"
#include "telnet.hpp"
#include "terminal.hpp"

#include <atomic>
#include <cstddef>
#include <stop_token>
#include <string_view>

namespace ts {

struct SessionOptions {
    int fps = 30;
    bool telnet = true;      // speak the telnet protocol
    bool socket = true;      // file descriptors are sockets (use send with MSG_NOSIGNAL)
    const std::atomic<bool>* shutdown = nullptr;
};

// Writes all of `data`, retrying on EINTR. Returns false if the peer is gone or stuck.
bool send_all(int fd, std::string_view data, bool socket);

// One terminal viewer (telnet or a raw socket): decodes keys, feeds them to a
// Presenter and sends its frames as minimal ANSI updates.
class Session {
public:
    Session(DeckSource& source, int in_fd, int out_fd, SessionOptions options);
    void run(std::stop_token stop);

private:
    void handle_input(const char* bytes, std::size_t n);
    void handle_key(const KeyEvent& ev);
    bool send(std::string_view data);

    int in_fd_;
    int out_fd_;
    SessionOptions options_;
    Presenter presenter_;
    TelnetDecoder telnet_;
    KeyDecoder keys_;
    ScreenEncoder screen_;
    bool closed_ = false;
    bool awaiting_size_report_ = false;
};

}  // namespace ts
