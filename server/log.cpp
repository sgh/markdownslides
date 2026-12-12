#include "log.hpp"

#include <ctime>
#include <mutex>
#include <print>

namespace mds {

namespace {
std::mutex g_log_mutex;
}

void log_message(std::string_view message) {
    const std::time_t now = std::time(nullptr);
    std::tm tm_local{};
    localtime_r(&now, &tm_local);
    char stamp[32] = {};
    std::strftime(stamp, sizeof stamp, "%H:%M:%S", &tm_local);
    const std::lock_guard lock(g_log_mutex);
    std::println(stderr, "[{}] {}", stamp, message);
}

}  // namespace mds
