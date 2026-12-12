#include "session.hpp"

#include "deck.hpp"

#include <algorithm>
#include <cerrno>
#include <cmath>

#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

namespace ts {

bool send_all(int fd, std::string_view data, bool socket) {
    std::size_t off = 0;
    while (off < data.size()) {
        const ssize_t n = socket ? ::send(fd, data.data() + off, data.size() - off, MSG_NOSIGNAL)
                                 : ::write(fd, data.data() + off, data.size() - off);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return false;  // includes EAGAIN after the socket send timeout: client is stuck
        }
        off += static_cast<std::size_t>(n);
    }
    return true;
}

Session::Session(DeckSource& source, int in_fd, int out_fd, SessionOptions options)
    : in_fd_(in_fd), out_fd_(out_fd), options_(options), presenter_(source, false) {}

bool Session::send(std::string_view data) {
    if (!send_all(out_fd_, data, options_.socket)) {
        closed_ = true;
        return false;
    }
    return true;
}

void Session::handle_key(const KeyEvent& ev) {
    if (ev.code == KeyCode::SizeReport) {
        if (awaiting_size_report_ && ev.a >= 5 && ev.b >= 10) {
            awaiting_size_report_ = false;
            presenter_.set_size(ev.b, ev.a);
        }
        return;
    }
    presenter_.handle_key(ev);
}

void Session::handle_input(const char* bytes, std::size_t n) {
    std::string data;
    if (options_.telnet) {
        std::string reply;
        telnet_.feed(bytes, n, data, reply);
        if (!reply.empty()) {
            send(reply);
        }
        int w = 0;
        int h = 0;
        if (telnet_.take_size(w, h)) {
            awaiting_size_report_ = false;  // NAWS is authoritative
            presenter_.set_size(w, h);
        }
        if (telnet_.take_interrupt()) {
            presenter_.request_quit();
        }
    } else {
        data.assign(bytes, n);
    }
    std::vector<KeyEvent> events;
    keys_.feed(data, events);
    for (const KeyEvent& ev : events) {
        handle_key(ev);
    }
}

void Session::run(std::stop_token stop) {
    std::string init;
    if (options_.telnet) {
        init += telnet_handshake();
    }
    init += terminal_init(plain_text(presenter_.deck().title));
    // Ask the terminal where the cursor lands at (999,999): the reply reveals the window size
    // for clients that do not support telnet NAWS (e.g. raw netcat in a raw-mode terminal).
    init += "\x1b" "7\x1b[999;999H\x1b[6n\x1b" "8";
    awaiting_size_report_ = true;
    if (!send(init)) {
        return;
    }
    presenter_.start(0.3);  // give the client a moment to report its size

    const int frame_ms = std::max(5, 1000 / std::max(1, options_.fps));
    char buf[4096];
    while (!stop.stop_requested() && !presenter_.quit_requested() && !closed_) {
        if (options_.shutdown != nullptr && options_.shutdown->load()) {
            break;
        }
        int timeout = presenter_.needs_frame() ? frame_ms : 250;
        const double auto_wait = presenter_.seconds_to_auto_step();
        if (auto_wait >= 0.0) {
            timeout = std::min(timeout, static_cast<int>(std::ceil(auto_wait * 1000.0)));
        }
        if (keys_.has_pending()) {
            timeout = std::min(timeout, 50);
        }
        pollfd pfd{};
        pfd.fd = in_fd_;
        pfd.events = POLLIN;
        const int r = ::poll(&pfd, 1, timeout);
        if (r < 0) {
            if (errno == EINTR) {
                continue;
            }
            break;
        }
        if (r > 0) {
            if ((pfd.revents & POLLIN) != 0) {
                const ssize_t n = ::read(in_fd_, buf, sizeof buf);
                if (n <= 0) {
                    break;
                }
                handle_input(buf, static_cast<std::size_t>(n));
            } else if ((pfd.revents & (POLLHUP | POLLERR | POLLNVAL)) != 0) {
                break;
            }
        } else if (keys_.has_pending()) {
            std::vector<KeyEvent> events;
            keys_.flush(events);
            for (const KeyEvent& ev : events) {
                handle_key(ev);
            }
        }
        presenter_.refresh_deck();
        if (presenter_.quit_requested() || closed_) {
            break;
        }
        presenter_.tick();
        if (presenter_.needs_frame()) {
            Canvas frame = presenter_.compose();
            presenter_.draw_overlays(frame);
            if (presenter_.take_repaint()) {
                screen_.invalidate();
            }
            const std::string bytes = screen_.encode(frame);
            if (!bytes.empty() && !send(bytes)) {
                break;
            }
        }
    }
    if (!closed_) {
        send(terminal_restore());
    }
}

}  // namespace ts
