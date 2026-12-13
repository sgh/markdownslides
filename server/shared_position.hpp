#pragma once

#include <cstdint>
#include <mutex>

namespace mds {

// Where the presentation is when every viewer shows the same slide (--shared): the slide and
// build step the last viewer to move went to. Each viewer's session publishes its own moves and
// follows everyone else's. Thread safe.
class SharedPosition {
public:
    // Records a move to (index, step); `seen` becomes its version, so the session that made it
    // does not follow it again.
    void publish(int index, int step, std::uint64_t& seen) {
        const std::lock_guard<std::mutex> lock(mutex_);
        index_ = index;
        step_ = step;
        ++version_;
        seen = version_;
    }

    // True if another session moved since `seen`: (index, step) is where to, and `seen` is updated.
    bool fetch(std::uint64_t& seen, int& index, int& step) const {
        const std::lock_guard<std::mutex> lock(mutex_);
        if (version_ == seen) {
            return false;
        }
        seen = version_;
        index = index_;
        step = step_;
        return true;
    }

private:
    mutable std::mutex mutex_;
    int index_ = 0;
    int step_ = 0;
    std::uint64_t version_ = 0;  // 0: nobody has moved yet
};

}  // namespace mds
