#pragma once

#include <string_view>

namespace mds {

// Thread-safe, timestamped log line on stderr.
void log_message(std::string_view message);

}  // namespace mds
