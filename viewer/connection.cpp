#include "connection.hpp"

#include <cerrno>
#include <cstring>

#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

namespace mdsv {

Connection::~Connection() {
    if (thread_.joinable()) {
        thread_.request_stop();
        thread_.join();
    }
    if (fd_ >= 0) {
        ::close(fd_);
    }
}

bool Connection::open(const std::string& host, const std::string& port, std::string& error) {
    addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    addrinfo* res = nullptr;
    const int rc = ::getaddrinfo(host.c_str(), port.c_str(), &hints, &res);
    if (rc != 0) {
        error = std::string("cannot resolve ") + host + ": " + gai_strerror(rc);
        return false;
    }
    for (addrinfo* ai = res; ai != nullptr; ai = ai->ai_next) {
        const int fd = ::socket(ai->ai_family, ai->ai_socktype | SOCK_CLOEXEC, ai->ai_protocol);
        if (fd < 0) {
            continue;
        }
        if (::connect(fd, ai->ai_addr, ai->ai_addrlen) == 0) {
            fd_ = fd;
            break;
        }
        error = std::string("cannot connect to ") + host + ":" + port + ": " + std::strerror(errno);
        ::close(fd);
    }
    ::freeaddrinfo(res);
    if (fd_ < 0) {
        return false;
    }
    const int one = 1;
    ::setsockopt(fd_, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
    return true;
}

void Connection::start(WakeFn wake) {
    wake_ = wake;
    thread_ = std::jthread(&Connection::reader_main, this);
}

void Connection::reader_main(std::stop_token stop, Connection* self) {
    self->reader(stop);
}

bool Connection::send(std::string_view data) {
    std::size_t off = 0;
    while (off < data.size()) {
        const ssize_t n = ::send(fd_, data.data() + off, data.size() - off, MSG_NOSIGNAL);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return false;
        }
        off += static_cast<std::size_t>(n);
    }
    return true;
}

bool Connection::take(std::vector<Message>& out, std::string& error) {
    const std::lock_guard lock(mutex_);
    for (Message& m : inbox_) {
        out.push_back(std::move(m));
    }
    inbox_.clear();
    error = error_;
    return !closed_;
}

void Connection::reader(std::stop_token stop) {
    mds::proto::MessageReader splitter;
    char buf[65536];
    std::string why;
    while (!stop.stop_requested()) {
        pollfd pfd{};
        pfd.fd = fd_;
        pfd.events = POLLIN;
        const int r = ::poll(&pfd, 1, 200);
        if (r < 0 && errno != EINTR) {
            why = std::strerror(errno);
            break;
        }
        if (r <= 0) {
            continue;
        }
        const ssize_t n = ::recv(fd_, buf, sizeof buf, 0);
        if (n == 0) {
            break;
        }
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            why = std::strerror(errno);
            break;
        }
        splitter.feed(buf, static_cast<std::size_t>(n));
        std::vector<Message> got;
        Message m;
        bool bad = false;
        while (splitter.next(m.type, m.payload, bad)) {
            got.push_back(std::move(m));
            m = Message{};
        }
        if (!got.empty()) {
            const std::lock_guard lock(mutex_);
            for (Message& g : got) {
                inbox_.push_back(std::move(g));
            }
        }
        if (bad) {
            why = "malformed data from server";
            break;
        }
        if (!got.empty() && wake_ != nullptr) {
            wake_();
        }
    }
    {
        const std::lock_guard lock(mutex_);
        closed_ = true;
        error_ = why;
    }
    if (wake_ != nullptr) {
        wake_();
    }
}

}  // namespace mdsv
