#include "server.hpp"

#include "gpu_session.hpp"
#include "log.hpp"
#include "session.hpp"

#include <cerrno>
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
    int gpu_fd = -1;
    if (!options.gpu_port.empty()) {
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
            if (gpu) {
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
