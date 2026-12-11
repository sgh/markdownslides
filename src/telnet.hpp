#pragma once

#include <cstddef>
#include <string>

namespace ts {

// Option negotiation sent to new telnet clients: server echoes, character mode, window size reports.
std::string telnet_handshake();

// Strips telnet protocol (IAC sequences) from a byte stream and tracks NAWS window-size reports.
class TelnetDecoder {
public:
    // Appends application data to `data` and any protocol replies that must be sent to `reply`.
    void feed(const char* bytes, std::size_t n, std::string& data, std::string& reply);
    // Returns true (once) when the client reported a new window size.
    bool take_size(int& width, int& height);
    // Returns true (once) when the client sent an interrupt (IAC IP).
    bool take_interrupt();

private:
    enum class State { Data, Iac, Option, Sub, SubIac };

    void handle_option(unsigned char verb, unsigned char option, std::string& reply);
    void handle_subnegotiation();

    State state_ = State::Data;
    unsigned char verb_ = 0;
    std::string sub_;
    int width_ = 0;
    int height_ = 0;
    bool size_dirty_ = false;
    bool interrupt_ = false;
};

}  // namespace ts
