#include "server.hpp"

#include "gpu_session.hpp"
#include "log.hpp"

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

namespace mds {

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

void client_main(std::stop_token stop, int fd, DeckSource* source, const std::atomic<bool>* shutdown,
                     SharedPosition* shared, std::shared_ptr<std::atomic<bool>> finished, std::string peer) {
    {
        GpuSession session(*source, fd, shutdown, shared);
        session.run(stop);
    }
    ::shutdown(fd, SHUT_RDWR);
    ::close(fd);
    log_message(std::format("{} disconnected", peer));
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
    const int listen_fd = open_listener(options.bind_address, options.port);
    if (listen_fd < 0) {
        if (options.bound_port != nullptr) {
            options.bound_port->store(-1);
        }
        return 1;
    }
    sockaddr_storage bound{};
    socklen_t bound_len = sizeof bound;
    int port = 0;
    if (::getsockname(listen_fd, reinterpret_cast<sockaddr*>(&bound), &bound_len) == 0) {
        port = bound.ss_family == AF_INET6 ? ntohs(reinterpret_cast<const sockaddr_in6*>(&bound)->sin6_port)
                                           : ntohs(reinterpret_cast<const sockaddr_in*>(&bound)->sin_port);
    }
    log_message(std::format("serving on {}:{}  (connect with: mdslides-view <host> {})", options.bind_address,
                            port, port));
    if (options.bound_port != nullptr) {
        options.bound_port->store(port);
    }

    SharedPosition shared;  // --shared: outlives the viewers' threads (declared before them)
    std::list<ClientSlot> clients;
    while (!shutdown.load()) {
        pollfd pfd{};
        pfd.fd = listen_fd;
        pfd.events = POLLIN;
        const int r = ::poll(&pfd, 1, 250);

        for (std::list<ClientSlot>::iterator it = clients.begin(); it != clients.end();) {
            if (it->finished->load()) {
                it = clients.erase(it);
            } else {
                ++it;
            }
        }
        source.poll();
        if (r <= 0 || (pfd.revents & POLLIN) == 0) {
            continue;
        }
        sockaddr_storage ss{};
        socklen_t len = sizeof ss;
        const int fd = ::accept4(listen_fd, reinterpret_cast<sockaddr*>(&ss), &len, SOCK_CLOEXEC);
        if (fd < 0) {
            continue;
        }
        const std::string peer = describe_peer(ss);
        if (static_cast<int>(clients.size()) >= options.max_clients) {
            ::close(fd);
            log_message(std::format("{} rejected (server full)", peer));
            continue;
        }
        const int one = 1;
        ::setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
        timeval tv{};
        tv.tv_sec = 10;  // drop viewers that stop reading instead of blocking forever
        ::setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);

        ClientSlot& slot = clients.emplace_back();
        slot.finished = std::make_shared<std::atomic<bool>>(false);
        slot.thread = std::jthread(client_main, fd, &source, &shutdown, options.shared ? &shared : nullptr, slot.finished, peer);
        log_message(std::format("{} connected ({} active)", peer, clients.size()));
    }

    log_message("shutting down");
    for (ClientSlot& c : clients) {
        c.thread.request_stop();
    }
    clients.clear();
    ::close(listen_fd);
    return 0;
}

}  // namespace mds
