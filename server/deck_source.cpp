#include "deck_source.hpp"

#include "log.hpp"

#include <format>
#include <system_error>

namespace mds {

namespace {

std::vector<std::filesystem::file_time_type> modification_times(const std::vector<std::string>& paths) {
    std::vector<std::filesystem::file_time_type> times;
    times.reserve(paths.size());
    for (const std::string& p : paths) {
        std::error_code ec;
        const std::filesystem::file_time_type t = std::filesystem::last_write_time(p, ec);
        times.push_back(ec ? std::filesystem::file_time_type::min() : t);  // missing files count too
    }
    return times;
}

std::vector<std::string> watch_list(const std::string& path, const Deck& deck) {
    std::vector<std::string> paths{path};
    paths.insert(paths.end(), deck.dependencies.begin(), deck.dependencies.end());
    return paths;
}

}  // namespace

DeckSource::DeckSource(std::string path, bool still, bool text)
    : path_(std::move(path)), still_(still), text_(text), deck_(std::make_shared<const Deck>()) {}

bool DeckSource::load(std::string& error) {
    Deck deck;
    if (!load_deck_file(path_, deck, error)) {
        return false;
    }
    if (text_) {
        make_text(deck);
    } else if (still_) {
        make_still(deck);
    }
    std::vector<std::string> watched = watch_list(path_, deck);
    std::vector<std::filesystem::file_time_type> mtimes = modification_times(watched);
    const std::lock_guard lock(mutex_);
    deck_ = std::make_shared<const Deck>(std::move(deck));
    watched_ = std::move(watched);
    mtimes_ = std::move(mtimes);
    ++generation_;
    last_check_ = std::chrono::steady_clock::now();
    return true;
}

std::shared_ptr<const Deck> DeckSource::current(std::uint64_t& generation) const {
    const std::lock_guard lock(mutex_);
    generation = generation_;
    return deck_;
}

void DeckSource::poll() {
    std::vector<std::string> watched;
    {
        const std::lock_guard lock(mutex_);
        const std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();
        if (reloading_ || now - last_check_ < std::chrono::seconds(1)) {
            return;
        }
        last_check_ = now;
        watched = watched_;
    }
    std::vector<std::filesystem::file_time_type> mtimes = modification_times(watched);
    {
        const std::lock_guard lock(mutex_);
        if (mtimes == mtimes_) {
            return;
        }
        mtimes_ = mtimes;  // don't retry a broken file every second; wait for the next change
        reloading_ = true;
    }

    // Parse and decode images without holding the lock, so other sessions keep rendering.
    Deck deck;
    std::string error;
    const bool ok = load_deck_file(path_, deck, error);
    if (ok && text_) {
        make_text(deck);
    } else if (ok && still_) {
        make_still(deck);
    }
    if (!ok) {
        log_message(std::format("reload failed: {}", error));
    } else {
        log_message(std::format("reloaded '{}': {} slides, {} warnings", path_, deck.slides.size(), deck.warnings.size()));
        for (const std::string& w : deck.warnings) {
            log_message("  warning: " + w);
        }
    }

    const std::lock_guard lock(mutex_);
    reloading_ = false;
    if (!ok) {
        return;
    }
    // The set of images may have changed; watch the new list from now on.
    watched_ = watch_list(path_, deck);
    if (watched_.size() != mtimes_.size() || watched_ != watched) {
        mtimes_ = modification_times(watched_);
    }
    deck_ = std::make_shared<const Deck>(std::move(deck));
    ++generation_;
}

}  // namespace mds
