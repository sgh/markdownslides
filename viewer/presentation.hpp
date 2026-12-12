#pragma once

// When frames really reach the screen (Wayland's presentation-time protocol): for --timing,
// which can then tell a frame the compositor showed a refresh late, or never, from one that was
// shown on time. Without Wayland (another platform, or built without it) attach() returns false.

#include <cstdint>
#include <vector>

struct GLFWwindow;

namespace mdsv {

class PresentationClock {
public:
    struct Report {
        std::uint64_t frame = 0;  // the number given to before_swap
        double draw_t = 0.0;      // the time the frame was drawn for (viewer clock)
        bool shown = false;       // false: discarded, never on screen
        double shown_at = 0.0;    // when it was shown (viewer clock), if `timed`
        bool timed = false;       // the compositor's clock is the viewer's (CLOCK_MONOTONIC)
        std::uint64_t refresh_count = 0;  // the display's refresh counter when it was shown
        double refresh = 0.0;     // the refresh period then, seconds (0: unknown)
    };

    PresentationClock() = default;
    PresentationClock(const PresentationClock&) = delete;
    PresentationClock& operator=(const PresentationClock&) = delete;
    ~PresentationClock();

    // Starts listening on the window's surface. `clock_offset`: viewer time = CLOCK_MONOTONIC
    // seconds - clock_offset.
    bool attach(GLFWwindow* window, double clock_offset);
    // Asks to be told about the frame about to be swapped (call right before the swap).
    void before_swap(std::uint64_t frame, double draw_t);
    // Moves what the compositor has reported since the last call into `out`.
    void collect(std::vector<Report>& out);

    // Internal: called from the protocol's callbacks.
    struct Impl;

private:
    Impl* impl_ = nullptr;
};

}  // namespace mdsv
