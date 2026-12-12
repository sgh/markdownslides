#include "presentation.hpp"

#if defined(MDSV_WAYLAND)

#include <GLFW/glfw3.h>
#define GLFW_EXPOSE_NATIVE_WAYLAND
#include <GLFW/glfw3native.h>

#include "presentation-time-client-protocol.h"

#include <wayland-client.h>

#include <cstring>
#include <ctime>

namespace mdsv {

struct PresentationClock::Impl {
    wl_display* display = nullptr;
    wl_surface* surface = nullptr;
    wl_event_queue* queue = nullptr;
    wl_registry* registry = nullptr;
    wp_presentation* presentation = nullptr;
    bool monotonic = false;
    double clock_offset = 0.0;
    std::vector<Report> reports;
};

namespace {

// One frame waiting for its feedback.
struct Pending {
    PresentationClock::Impl* owner = nullptr;
    PresentationClock::Report report;
};

void on_global(void* data, wl_registry* registry, std::uint32_t name, const char* interface, std::uint32_t) {
    PresentationClock::Impl* impl = static_cast<PresentationClock::Impl*>(data);
    if (std::strcmp(interface, wp_presentation_interface.name) == 0 && impl->presentation == nullptr) {
        impl->presentation =
            static_cast<wp_presentation*>(wl_registry_bind(registry, name, &wp_presentation_interface, 1));
    }
}

void on_global_remove(void*, wl_registry*, std::uint32_t) {}

const wl_registry_listener kRegistryListener = {on_global, on_global_remove};

void on_clock_id(void* data, wp_presentation*, std::uint32_t clock) {
    static_cast<PresentationClock::Impl*>(data)->monotonic = clock == CLOCK_MONOTONIC;
}

const wp_presentation_listener kPresentationListener = {on_clock_id};

void on_sync_output(void*, struct wp_presentation_feedback*, wl_output*) {}

void on_presented(void* data, struct wp_presentation_feedback* feedback, std::uint32_t tv_sec_hi, std::uint32_t tv_sec_lo,
                  std::uint32_t tv_nsec, std::uint32_t refresh, std::uint32_t seq_hi, std::uint32_t seq_lo,
                  std::uint32_t) {
    Pending* p = static_cast<Pending*>(data);
    PresentationClock::Impl* impl = p->owner;
    const double secs = static_cast<double>((static_cast<std::uint64_t>(tv_sec_hi) << 32) | tv_sec_lo) +
                        static_cast<double>(tv_nsec) * 1e-9;
    p->report.shown = true;
    p->report.timed = impl->monotonic;
    p->report.shown_at = secs - impl->clock_offset;
    p->report.refresh_count = (static_cast<std::uint64_t>(seq_hi) << 32) | seq_lo;
    p->report.refresh = static_cast<double>(refresh) * 1e-9;
    impl->reports.push_back(p->report);
    wp_presentation_feedback_destroy(feedback);
    delete p;
}

void on_discarded(void* data, struct wp_presentation_feedback* feedback) {
    Pending* p = static_cast<Pending*>(data);
    p->report.shown = false;
    p->owner->reports.push_back(p->report);
    wp_presentation_feedback_destroy(feedback);
    delete p;
}

const wp_presentation_feedback_listener kFeedbackListener = {on_sync_output, on_presented, on_discarded};

}  // namespace

PresentationClock::~PresentationClock() {
    if (impl_ == nullptr) {
        return;
    }
    // Feedback still pending is dropped with the queue (its Pending records leak only at exit).
    if (impl_->presentation != nullptr) {
        wp_presentation_destroy(impl_->presentation);
    }
    if (impl_->registry != nullptr) {
        wl_registry_destroy(impl_->registry);
    }
    if (impl_->queue != nullptr) {
        wl_event_queue_destroy(impl_->queue);
    }
    delete impl_;
}

bool PresentationClock::attach(GLFWwindow* window, double clock_offset) {
#if GLFW_VERSION_MAJOR > 3 || (GLFW_VERSION_MAJOR == 3 && GLFW_VERSION_MINOR >= 4)
    if (glfwGetPlatform() != GLFW_PLATFORM_WAYLAND) {
        return false;
    }
#endif
    wl_display* display = glfwGetWaylandDisplay();
    wl_surface* surface = glfwGetWaylandWindow(window);
    if (display == nullptr || surface == nullptr) {
        return false;
    }
    impl_ = new Impl;
    impl_->display = display;
    impl_->surface = surface;
    impl_->clock_offset = clock_offset;
    // A queue of our own: GLFW dispatches the default one, these events are ours to dispatch.
    impl_->queue = wl_display_create_queue(display);
    wl_display* wrapped = static_cast<wl_display*>(wl_proxy_create_wrapper(display));
    wl_proxy_set_queue(reinterpret_cast<wl_proxy*>(wrapped), impl_->queue);
    impl_->registry = wl_display_get_registry(wrapped);
    wl_proxy_wrapper_destroy(wrapped);
    wl_registry_add_listener(impl_->registry, &kRegistryListener, impl_);
    wl_display_roundtrip_queue(display, impl_->queue);
    if (impl_->presentation == nullptr) {
        return false;
    }
    wp_presentation_add_listener(impl_->presentation, &kPresentationListener, impl_);
    wl_display_roundtrip_queue(display, impl_->queue);  // the clock_id event
    return true;
}

void PresentationClock::before_swap(std::uint64_t frame, double draw_t) {
    if (impl_ == nullptr || impl_->presentation == nullptr) {
        return;
    }
    // The feedback object is created on our queue: the presentation global was bound on it.
    struct wp_presentation_feedback* feedback = wp_presentation_feedback(impl_->presentation, impl_->surface);
    Pending* p = new Pending;
    p->owner = impl_;
    p->report.frame = frame;
    p->report.draw_t = draw_t;
    wp_presentation_feedback_add_listener(feedback, &kFeedbackListener, p);
}

void PresentationClock::collect(std::vector<Report>& out) {
    if (impl_ == nullptr) {
        return;
    }
    // GLFW reads the socket while polling for events; this dispatches what it read for us.
    wl_display_dispatch_queue_pending(impl_->display, impl_->queue);
    for (const Report& r : impl_->reports) {
        out.push_back(r);
    }
    impl_->reports.clear();
}

}  // namespace mdsv

#else

namespace mdsv {

struct PresentationClock::Impl {};

PresentationClock::~PresentationClock() = default;
bool PresentationClock::attach(GLFWwindow*, double) { return false; }
void PresentationClock::before_swap(std::uint64_t, double) {}
void PresentationClock::collect(std::vector<Report>&) {}

}  // namespace mdsv

#endif
