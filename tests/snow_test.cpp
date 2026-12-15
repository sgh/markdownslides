// The snow effect's simulation (viewer/snow.cpp) on its own: flakes settle on top of content and
// pile up there, there are never more than kMaxFlakes, the oldest fade out to make room, snow
// falls again when its content goes, and paused nothing new falls in.
#include "snow.hpp"

#include <cstdint>
#include <cstdio>
#include <vector>

namespace {

int failures = 0;

void check(bool ok, const char* what) {
    if (!ok) {
        std::printf("FAIL: %s\n", what);
        ++failures;
    }
}

constexpr int kW = 1000;
constexpr int kH = 600;
constexpr float kBarTop = 300.0f;
constexpr float kBarBottom = 330.0f;
constexpr float kBarLeft = 200.0f;
constexpr float kBarRight = 800.0f;

// A mask the size of the slide: one solid bar.
std::vector<std::uint8_t> bar_mask(bool with_bar) {
    std::vector<std::uint8_t> m(static_cast<std::size_t>(kW) * kH * 4, 0);
    if (!with_bar) {
        return m;
    }
    for (int y = static_cast<int>(kBarTop); y < static_cast<int>(kBarBottom); ++y) {
        for (int x = static_cast<int>(kBarLeft); x < static_cast<int>(kBarRight); ++x) {
            m[(static_cast<std::size_t>(y) * kW + static_cast<std::size_t>(x)) * 4 + 3] = 255;
        }
    }
    return m;
}

}  // namespace

int main() {
    mdsv::SnowField field;
    field.reset(static_cast<float>(kW), static_cast<float>(kH), 1234u);
    const std::vector<std::uint8_t> bar = bar_mask(true);
    field.set_mask(bar.data(), kW, kH);
    mdsv::SnowSettings s;
    s.density = 1.5f;
    const double dt = 1.0 / 60.0;

    // Snowing for a minute and a half: snow lies on the bar, on top of it, never inside it.
    std::size_t most = 0;
    for (int i = 0; i < 90 * 60; ++i) {
        field.advance(dt, s);
        most = std::max(most, field.flakes().size());
    }
    check(most <= mdsv::SnowField::kMaxFlakes, "at most kMaxFlakes flakes");
    std::size_t on_bar = 0;
    std::size_t inside = 0;
    std::size_t elsewhere = 0;
    float highest = kBarTop;
    for (const mdsv::Flake& f : field.flakes()) {
        if (!f.landed) {
            continue;
        }
        if (f.y >= kBarTop && f.y < kBarBottom) {
            ++inside;
        } else if (f.y < kBarTop && f.x >= kBarLeft - 20.0f && f.x <= kBarRight + 20.0f) {
            ++on_bar;
            highest = std::min(highest, f.y);
        } else {
            ++elsewhere;
        }
    }
    std::printf("after 90 s: %zu flakes (most %zu), %zu settled on the bar (top at %.1f), %zu inside, %zu "
                "elsewhere\n",
                field.flakes().size(), most, on_bar, static_cast<double>(highest), inside, elsewhere);
    check(on_bar > 150, "snow settles on the bar");
    check(inside == 0, "no snow inside the bar");
    check(elsewhere == 0, "snow settles only on the bar");
    check(highest < kBarTop - field.cell() * 1.5f, "snow piles up on the bar");

    // Long after the limit is reached: still at most kMaxFlakes, and the snow is renewed (the
    // oldest faded, new flakes settled).
    for (int i = 0; i < 120 * 60; ++i) {
        field.advance(dt, s);
        most = std::max(most, field.flakes().size());
    }
    check(most <= mdsv::SnowField::kMaxFlakes, "still at most kMaxFlakes flakes");
    check(field.flakes().size() > mdsv::SnowField::kMaxFlakes - 100, "it fills up to the limit");
    std::size_t fading = 0;
    for (const mdsv::Flake& f : field.flakes()) {
        fading += f.fading ? 1 : 0;
    }
    check(fading > 0 && fading < 200, "the oldest are fading out to make room");
    check(field.flakes().front().fading, "the oldest flake is the one fading");
    std::printf("after 210 s: %zu flakes, %zu settled, %zu fading\n", field.flakes().size(), field.landed_count(),
                fading);

    // Paused: nothing new falls in; what is in the air falls out, the settled snow stays.
    s.falling_in = false;
    for (int i = 0; i < 30 * 60; ++i) {
        field.advance(dt, s);
    }
    check(field.settled(), "paused, the snow comes to rest");
    check(field.landed_count() > 100, "paused, the settled snow stays");

    // The bar goes: its snow falls off the slide.
    const std::vector<std::uint8_t> none = bar_mask(false);
    field.set_mask(none.data(), kW, kH);
    for (int i = 0; i < 30 * 60; ++i) {
        field.advance(dt, s);
    }
    check(field.landed_count() == 0, "without content the snow falls away");

    // A coarse mask (a mipmap level) works the same.
    mdsv::SnowField coarse;
    coarse.reset(static_cast<float>(kW), static_cast<float>(kH), 99u);
    std::vector<std::uint8_t> small(static_cast<std::size_t>(kW / 4) * (kH / 4) * 4, 0);
    for (int y = static_cast<int>(kBarTop) / 4; y < static_cast<int>(kBarBottom) / 4; ++y) {
        for (int x = static_cast<int>(kBarLeft) / 4; x < static_cast<int>(kBarRight) / 4; ++x) {
            small[(static_cast<std::size_t>(y) * (kW / 4) + static_cast<std::size_t>(x)) * 4 + 3] = 255;
        }
    }
    coarse.set_mask(small.data(), kW / 4, kH / 4);
    mdsv::SnowSettings c;
    for (int i = 0; i < 40 * 60; ++i) {
        coarse.advance(dt, c);
    }
    std::size_t coarse_on_bar = 0;
    for (const mdsv::Flake& f : coarse.flakes()) {
        coarse_on_bar += (f.landed && f.y < kBarTop && f.y > kBarTop - 60.0f) ? 1 : 0;
    }
    std::printf("coarse mask: %zu settled, %zu on the bar\n", coarse.landed_count(), coarse_on_bar);
    check(coarse_on_bar > 20 && coarse_on_bar == coarse.landed_count(), "a coarse mask works the same");

    // The slide laid out again half as large again (a resized window): the settled snow stays,
    // on top of the bar.
    {
        mdsv::SnowField big;
        big.reset(static_cast<float>(kW), static_cast<float>(kH), 7u);
        big.set_mask(bar.data(), kW, kH);
        mdsv::SnowSettings b;
        for (int i = 0; i < 40 * 60; ++i) {
            big.advance(dt, b);
        }
        const std::size_t before = big.landed_count();
        big.resize(static_cast<float>(kW) * 1.5f, static_cast<float>(kH) * 1.5f);
        big.set_mask(bar.data(), kW, kH);  // the same picture, now of the larger slide
        big.advance(0.1, b);
        std::size_t kept = 0;
        std::size_t wrong = 0;
        for (const mdsv::Flake& f : big.flakes()) {
            if (!f.landed) {
                continue;
            }
            const bool on_top = f.y < kBarTop * 1.5f && f.y > kBarTop * 1.5f - 60.0f;
            kept += on_top ? 1 : 0;
            wrong += on_top ? 0 : 1;
        }
        std::printf("resized: %zu settled before, %zu after (%zu elsewhere)\n", before, kept, wrong);
        check(kept * 10 >= before * 9, "a resize keeps the settled snow");
        check(wrong == 0, "after a resize the snow is still on top of the bar");
    }

    if (failures == 0) {
        std::printf("snow ok\n");
    }
    return failures == 0 ? 0 : 1;
}
