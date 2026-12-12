#pragma once

#include "protocol.hpp"

#include <mutex>
#include <stop_token>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace mdsv {

struct Message {
    mds::proto::MsgType type{};
    std::string payload;
};

// TCP connection to mdslides-server. A reader thread splits incoming bytes into messages and wakes
// the render loop; everything else happens on the caller's thread.
class Connection {
public:
    using WakeFn = void (*)();

    Connection() = default;
    Connection(const Connection&) = delete;
    Connection& operator=(const Connection&) = delete;
    ~Connection();

    bool open(const std::string& host, const std::string& port, std::string& error);
    // Starts the reader thread; `wake` is called (from that thread) whenever messages arrive.
    void start(WakeFn wake);
    bool send(std::string_view data);
    // Moves every received message into `out`. Returns false once the connection has closed and
    // all its messages have been taken; `error` then says why (empty for a clean close).
    bool take(std::vector<Message>& out, std::string& error);

private:
    static void reader_main(std::stop_token stop, Connection* self);
    void reader(std::stop_token stop);

    int fd_ = -1;
    WakeFn wake_ = nullptr;
    std::mutex mutex_;
    std::vector<Message> inbox_;
    bool closed_ = false;
    std::string error_;
    std::jthread thread_;  // declared last: stopped and joined first
};

}  // namespace mdsv
