#include "telnet.hpp"

namespace ts {

namespace {

constexpr unsigned char kIac = 255;
constexpr unsigned char kDont = 254;
constexpr unsigned char kDo = 253;
constexpr unsigned char kWont = 252;
constexpr unsigned char kWill = 251;
constexpr unsigned char kSb = 250;
constexpr unsigned char kIp = 244;
constexpr unsigned char kSe = 240;

constexpr unsigned char kOptEcho = 1;
constexpr unsigned char kOptSga = 3;
constexpr unsigned char kOptNaws = 31;

void append3(std::string& out, unsigned char a, unsigned char b, unsigned char c) {
    out.push_back(static_cast<char>(a));
    out.push_back(static_cast<char>(b));
    out.push_back(static_cast<char>(c));
}

}  // namespace

std::string telnet_handshake() {
    std::string out;
    append3(out, kIac, kWill, kOptEcho);
    append3(out, kIac, kWill, kOptSga);
    append3(out, kIac, kDo, kOptSga);
    append3(out, kIac, kDo, kOptNaws);
    return out;
}

void TelnetDecoder::feed(const char* bytes, std::size_t n, std::string& data, std::string& reply) {
    for (std::size_t i = 0; i < n; ++i) {
        const auto b = static_cast<unsigned char>(bytes[i]);
        switch (state_) {
            case State::Data:
                if (b == kIac) {
                    state_ = State::Iac;
                } else {
                    data.push_back(static_cast<char>(b));
                }
                break;
            case State::Iac:
                if (b == kIac) {
                    data.push_back(static_cast<char>(b));
                    state_ = State::Data;
                } else if (b == kWill || b == kWont || b == kDo || b == kDont) {
                    verb_ = b;
                    state_ = State::Option;
                } else if (b == kSb) {
                    sub_.clear();
                    state_ = State::Sub;
                } else {
                    if (b == kIp) {
                        interrupt_ = true;
                    }
                    state_ = State::Data;
                }
                break;
            case State::Option:
                handle_option(verb_, b, reply);
                state_ = State::Data;
                break;
            case State::Sub:
                if (b == kIac) {
                    state_ = State::SubIac;
                } else if (sub_.size() < 64) {
                    sub_.push_back(static_cast<char>(b));
                }
                break;
            case State::SubIac:
                if (b == kSe) {
                    handle_subnegotiation();
                    state_ = State::Data;
                } else {
                    if (sub_.size() < 64) {
                        sub_.push_back(static_cast<char>(b));  // escaped 0xFF inside the subnegotiation
                    }
                    state_ = State::Sub;
                }
                break;
        }
    }
}

void TelnetDecoder::handle_option(unsigned char verb, unsigned char option, std::string& reply) {
    if (verb == kWill && option != kOptNaws && option != kOptSga) {
        append3(reply, kIac, kDont, option);
    } else if (verb == kDo && option != kOptEcho && option != kOptSga) {
        append3(reply, kIac, kWont, option);
    }
}

void TelnetDecoder::handle_subnegotiation() {
    if (sub_.size() >= 5 && static_cast<unsigned char>(sub_[0]) == kOptNaws) {
        const int w = (static_cast<unsigned char>(sub_[1]) << 8) | static_cast<unsigned char>(sub_[2]);
        const int h = (static_cast<unsigned char>(sub_[3]) << 8) | static_cast<unsigned char>(sub_[4]);
        if (w > 0 && h > 0) {
            width_ = w;
            height_ = h;
            size_dirty_ = true;
        }
    }
}

bool TelnetDecoder::take_size(int& width, int& height) {
    if (!size_dirty_) {
        return false;
    }
    size_dirty_ = false;
    width = width_;
    height = height_;
    return true;
}

bool TelnetDecoder::take_interrupt() {
    const bool v = interrupt_;
    interrupt_ = false;
    return v;
}

}  // namespace ts
