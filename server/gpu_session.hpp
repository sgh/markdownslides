#pragma once

#include "deck_source.hpp"
#include "presenter.hpp"
#include "shared_position.hpp"
#include "protocol.hpp"
#include "stage.hpp"

#include "fonts.hpp"
#include "slide_style.hpp"
#include "rich.hpp"

#include <atomic>
#include <map>
#include <memory>
#include <tuple>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

namespace mds {

// One viewer. The server does all the work of deciding what to show: it lays every slide out
// into its own layer, places the layers on a 3D stage and plans camera and layer motion for
// transitions. The viewer only draws what it is sent (see protocol.hpp).
class GpuSession {
public:
    // `shared`: every viewer shows the same slide (null: this one goes its own way).
    GpuSession(DeckSource& source, int fd, const std::atomic<bool>* shutdown, SharedPosition* shared = nullptr);
    void run(std::stop_token stop);

private:
    void handle_message(proto::MsgType type, const std::string& payload);
    void handle_key(const KeyEvent& ev);
    void handle_overview_key(const KeyEvent& ev, double now);
    void apply_view(const proto::ViewSize& view);
    // Sends Reset, lays the deck out again and queues every slide layer for (re)sending.
    void rebuild();
    void send_stage(const std::vector<proto::TrackUpdate>& tracks);
    // Sends a slide's display list (if it changed) and its backdrop.
    void send_draw(int index, const proto::DrawList& list);
    void send_overlays();
    // Loads the deck's fonts (again, if the families changed) and sends faces the viewer lacks.
    void sync_fonts();
    [[nodiscard]] RichView rich_view() const;
    // Sends a slide fully composed: display list and pictures.
    void send_slide(int index, const RichOutput& out);
    // Sends the slide's animated background, if it differs from what the viewer has.
    void send_backdrop(int index);
    // Sends the native graphics (pictures, scenes) of a slide layer, if they changed.
    void send_graphics(int index, const std::vector<Graphic>& graphics);
    // Bitmap ids, sending the pixels first if the viewer does not have them yet. Vector images
    // are rendered at `w` x `h` (the size they will be shown at); bitmaps are sent as they are.
    std::uint32_t image_bitmap(const Image& image, int w, int h);
    std::uint32_t text_bitmap(const SceneElement& element);
    std::uint64_t image_key(const Image& image);
    // Drops bitmaps no slide uses any more, here and in the viewer.
    void prune_bitmaps();
    // Sends one not-yet-sent slide (nearest to the current one first). Returns false if none was left.
    bool send_next_background();
    // Queues a message; flush() writes everything queued as one batch ending in Sync, so the
    // viewer never draws half of an update (a camera cut without its transition, say).
    bool send(std::string_view data);
    bool flush();

    // --shared: publishes this viewer's moves and follows the others'.
    void sync_position();
    int fd_;
    const std::atomic<bool>* shutdown_;
    SharedPosition* shared_ = nullptr;
    std::uint64_t shared_seen_ = 0;  // the shared position's last version this session acted on
    int synced_index_ = -1;          // where this session was when it last synced
    int synced_step_ = -1;
    Presenter presenter_;
    StageDirector stage_;
    proto::MessageReader reader_;
    proto::ViewSize view_;
    bool ready_ = false;  // Hello received
    bool needs_rebuild_ = true;
    std::vector<bool> layer_sent_;
    int morph_layer_ = -1;
    // Slides just left, to be drawn fully built again (as the overview and the stage show slides
    // the viewer is not on) once the transition away from them is over: going back hides a slide's
    // build steps one by one before it is left.
    std::vector<int> left_slides_;
    double left_redraw_at_ = 0.0;  // a slide showing the current slide's morph content (see the frame loop)
    std::unique_ptr<FontSet> fonts_;
    std::string font_families_;  // "sans|mono" the fonts were loaded for
    int fonts_sent_ = 0;
    std::map<int, std::string> last_draw_;  // last Draw message per layer
    // Bitmaps the viewer has, by content (pixel hash, render size), so that a reloaded deck
    // reuses unchanged images instead of sending them again.
    std::map<std::tuple<std::uint64_t, int, int>, std::uint32_t> bitmaps_;
    std::map<const void*, std::uint64_t> content_keys_;  // this deck version's images -> hash
    std::map<int, std::vector<std::uint32_t>> layer_bitmaps_;  // bitmaps each layer last used
    bool prune_bitmaps_ = false;  // after a reload: forget unused bitmaps once all slides are sent
    std::uint32_t next_bitmap_ = 1;
    std::map<int, std::string> last_graphics_;  // last Graphics message per layer
    std::map<int, std::string> last_backdrop_;  // last Backdrop message per layer
    std::string last_hud_;
    std::u32string caption_;
    bool pause_sent_ = false;  // what the viewer was last told (proto::pause)  // what the overview caption shows ("" outside the overview)
    std::string pending_transition_;  // Transition message waiting for its target layer
    std::vector<std::uint32_t> pongs_;  // Pings answered after the pass that read them
    bool closed_ = false;
    std::string out_;  // queued messages of the current batch
};

}  // namespace mds
