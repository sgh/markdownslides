#include "server.hpp"

#include "gpu_session.hpp"
#include "log.hpp"
#include "session.hpp"

#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <format>
#include <list>
#include <memory>
#include <thread>

#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

namespace ts {

namespace {

struct ClientSlot {
    std::shared_ptr<std::atomic<bool>> finished;
    std::jthread thread;  // declared last: destroyed (joined) first
};

std::string describe_peer(const sockaddr_storage& ss) {
    char host[INET6_ADDRSTRLEN] = {};
    int port = 0;
    if (ss.ss_family == AF_INET) {
        const auto* in4 = reinterpret_cast<const sockaddr_in*>(&ss);
        inet_ntop(AF_INET, &in4->sin_addr, host, sizeof host);
        port = ntohs(in4->sin_port);
        return std::format("{}:{}", host, port);
    }
    if (ss.ss_family == AF_INET6) {
        const auto* in6 = reinterpret_cast<const sockaddr_in6*>(&ss);
        inet_ntop(AF_INET6, &in6->sin6_addr, host, sizeof host);
        port = ntohs(in6->sin6_port);
        return std::format("[{}]:{}", host, port);
    }
    return "unknown";
}

void client_main(std::stop_token stop, int fd, DeckSource* source, SessionOptions options,
                 std::shared_ptr<std::atomic<bool>> finished, std::string peer) {
    {
        Session session(*source, fd, fd, options);
        session.run(stop);
    }
    ::shutdown(fd, SHUT_RDWR);
    ::close(fd);
    log_message(std::format("{} disconnected", peer));
    finished->store(true);
}

void gpu_client_main(std::stop_token stop, int fd, DeckSource* source, int fps, const std::atomic<bool>* shutdown,
                     std::shared_ptr<std::atomic<bool>> finished, std::string peer) {
    {
        GpuSession session(*source, fd, fps, shutdown);
        session.run(stop);
    }
    ::shutdown(fd, SHUT_RDWR);
    ::close(fd);
    log_message(std::format("{} (gpu) disconnected", peer));
    finished->store(true);
}

// True if the client's first bytes are a GPU viewer's hello: a message header (u32 length, type
// Hello = 1) and the protocol magic "TSG1". Peeks without consuming; waits up to 250 ms. A telnet
// client sends nothing at first, or telnet negotiation, and is told apart at its first byte.
bool is_gpu_viewer(int fd) {
    static constexpr unsigned char kHello[] = {1, 'T', 'S', 'G', '1'};  // bytes 4..8
    unsigned char buf[9] = {};
    for (int waited = 0; waited < 250; waited += 10) {
        pollfd pfd{};
        pfd.fd = fd;
        pfd.events = POLLIN;
        if (::poll(&pfd, 1, 10) < 0 && errno != EINTR) {
            return false;
        }
        const ssize_t n = ::recv(fd, buf, sizeof buf, MSG_PEEK | MSG_DONTWAIT);
        if (n == 0) {
            return false;  // closed: whoever it was, the telnet session ends at once
        }
        if (n < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) {
                continue;
            }
            return false;
        }
        // Compare what has arrived; the length field (bytes 0..3) can be anything.
        for (ssize_t i = 4; i < n; ++i) {
            if (buf[i] != kHello[i - 4]) {
                return false;
            }
        }
        if (n >= static_cast<ssize_t>(sizeof buf)) {
            return true;
        }
    }
    return false;
}

// A connection on the port shared by telnet and GPU viewers: find out which it is.
void shared_client_main(std::stop_token stop, int fd, DeckSource* source, SessionOptions options, int fps,
                        const std::atomic<bool>* shutdown, std::shared_ptr<std::atomic<bool>> finished, std::string peer) {
    if (is_gpu_viewer(fd)) {
        log_message(std::format("{} is a GPU viewer", peer));
        gpu_client_main(stop, fd, source, fps, shutdown, std::move(finished), std::move(peer));
    } else {
        client_main(stop, fd, source, options, std::move(finished), std::move(peer));
    }
}

int open_listener(const std::string& bind_address, const std::string& port) {
    addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_flags = AI_PASSIVE;
    addrinfo* res = nullptr;
    const char* host = bind_address.empty() ? nullptr : bind_address.c_str();
    const int rc = ::getaddrinfo(host, port.c_str(), &hints, &res);
    if (rc != 0) {
        log_message(std::format("cannot resolve {}:{}: {}", bind_address, port, gai_strerror(rc)));
        return -1;
    }
    int fd = -1;
    for (addrinfo* ai = res; ai != nullptr; ai = ai->ai_next) {
        fd = ::socket(ai->ai_family, ai->ai_socktype | SOCK_CLOEXEC, ai->ai_protocol);
        if (fd < 0) {
            continue;
        }
        const int one = 1;
        ::setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
        if (::bind(fd, ai->ai_addr, ai->ai_addrlen) == 0 && ::listen(fd, 32) == 0) {
            break;
        }
        log_message(std::format("cannot listen on {}:{}: {}", bind_address, port, std::strerror(errno)));
        ::close(fd);
        fd = -1;
    }
    ::freeaddrinfo(res);
    return fd;
}

}  // namespace

int run_server(DeckSource& source, const ServerOptions& options, const std::atomic<bool>& shutdown) {
    int telnet_fd = -1;
    if (!options.port.empty()) {
        telnet_fd = open_listener(options.bind_address, options.port);
        if (telnet_fd < 0) {
            if (options.bound_gpu_port != nullptr) {
                options.bound_gpu_port->store(-1);
            }
            return 1;
        }
        log_message(std::format("serving on {}:{}  (connect with: telnet <host> {})", options.bind_address,
                                options.port, options.port));
    }
    // The same port for both (the default): one listener, and each connection is told apart by
    // its first bytes.
    const bool shared = !options.port.empty() && options.gpu_port == options.port;
    int gpu_fd = -1;
    if (shared) {
        log_message(std::format("GPU viewers on the same port  (connect with: telnetslides-view <host> {})",
                                options.port));
        if (options.bound_gpu_port != nullptr) {
            options.bound_gpu_port->store(std::atoi(options.port.c_str()));
        }
    } else if (!options.gpu_port.empty()) {
        gpu_fd = open_listener(options.bind_address, options.gpu_port);
        if (gpu_fd < 0) {
            if (telnet_fd >= 0) {
                ::close(telnet_fd);
            }
            if (options.bound_gpu_port != nullptr) {
                options.bound_gpu_port->store(-1);
            }
            return 1;
        }
        sockaddr_storage ss{};
        socklen_t len = sizeof ss;
        int port = 0;
        if (::getsockname(gpu_fd, reinterpret_cast<sockaddr*>(&ss), &len) == 0) {
            port = ss.ss_family == AF_INET6 ? ntohs(reinterpret_cast<const sockaddr_in6*>(&ss)->sin6_port)
                                            : ntohs(reinterpret_cast<const sockaddr_in*>(&ss)->sin_port);
        }
        log_message(std::format("GPU viewers on {}:{}  (connect with: telnetslides-view <host> {})",
                                options.bind_address, port, port));
        if (options.bound_gpu_port != nullptr) {
            options.bound_gpu_port->store(port);
        }
    }
    if (telnet_fd < 0 && gpu_fd < 0) {
        log_message("nothing to serve: both the telnet and the GPU port are disabled");
        return 1;
    }

    SessionOptions session_options;
    session_options.fps = options.fps;
    session_options.telnet = true;
    session_options.socket = true;
    session_options.shutdown = &shutdown;

    std::list<ClientSlot> clients;
    while (!shutdown.load()) {
        pollfd pfds[2]{};
        pfds[0].fd = telnet_fd;
        pfds[0].events = POLLIN;
        pfds[1].fd = gpu_fd;  // negative: ignored by poll
        pfds[1].events = POLLIN;
        const int r = ::poll(pfds, 2, 250);

        for (std::list<ClientSlot>::iterator it = clients.begin(); it != clients.end();) {
            if (it->finished->load()) {
                it = clients.erase(it);
            } else {
                ++it;
            }
        }
        source.poll();
        if (r <= 0) {
            continue;
        }

        for (int k = 0; k < 2; ++k) {
            if ((pfds[k].revents & POLLIN) == 0) {
                continue;
            }
            const bool gpu = k == 1;
            sockaddr_storage ss{};
            socklen_t len = sizeof ss;
            const int fd = ::accept4(pfds[k].fd, reinterpret_cast<sockaddr*>(&ss), &len, SOCK_CLOEXEC);
            if (fd < 0) {
                continue;
            }
            const std::string peer = describe_peer(ss);
            if (static_cast<int>(clients.size()) >= options.max_clients) {
                if (!gpu) {
                    static constexpr char kFull[] = "Sorry, this presentation is full. Try again later.\r\n";
                    ::send(fd, kFull, sizeof kFull - 1, MSG_NOSIGNAL);
                }
                ::close(fd);
                log_message(std::format("{} rejected (server full)", peer));
                continue;
            }
            const int one = 1;
            ::setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
            timeval tv{};
            tv.tv_sec = 10;  // drop clients that stop reading instead of blocking forever
            ::setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);

            ClientSlot& slot = clients.emplace_back();
            slot.finished = std::make_shared<std::atomic<bool>>(false);
            if (shared) {
                slot.thread = std::jthread(shared_client_main, fd, &source, session_options, options.fps, &shutdown,
                                           slot.finished, peer);
            } else if (gpu) {
                slot.thread = std::jthread(gpu_client_main, fd, &source, options.fps, &shutdown, slot.finished, peer);
            } else {
                slot.thread = std::jthread(client_main, fd, &source, session_options, slot.finished, peer);
            }
            log_message(std::format("{}{} connected ({} active)", peer, gpu ? " (gpu)" : "", clients.size()));
        }
    }

    log_message("shutting down");
    for (ClientSlot& c : clients) {
        c.thread.request_stop();
    }
    clients.clear();
    if (telnet_fd >= 0) {
        ::close(telnet_fd);
    }
    if (gpu_fd >= 0) {
        ::close(gpu_fd);
    }
    return 0;
}

}  // namespace ts
