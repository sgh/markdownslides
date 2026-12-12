#pragma once

#include "deck.hpp"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace mds {

// Owns the current deck and reloads it when the file on disk changes. Shared by all sessions.
class DeckSource {
public:
    // `still`: every version of the deck is made still (make_still); `text`: still, and only
    // text, tables and colours (make_text).
    explicit DeckSource(std::string path, bool still = false, bool text = false);

    bool load(std::string& error);
    // Current deck plus a generation number that changes on every successful reload.
    std::shared_ptr<const Deck> current(std::uint64_t& generation) const;
    // Checks the modification times of the deck and the images it uses (at most once per second)
    // and reloads if any of them changed.
    void poll();

private:
    std::string path_;
    bool still_ = false;
    bool text_ = false;
    mutable std::mutex mutex_;
    std::shared_ptr<const Deck> deck_;
    std::uint64_t generation_ = 0;
    std::vector<std::string> watched_;  // deck file first, then its images
    std::vector<std::filesystem::file_time_type> mtimes_;
    bool reloading_ = false;
    std::chrono::steady_clock::time_point last_check_{};
};

}  // namespace mds
