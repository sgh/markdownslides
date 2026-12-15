#include "effect_params.hpp"

#include "deck.hpp"

#include <format>

namespace mds {

namespace {

// Speed, scale and intensity are shared by every background; the fourth property is its own.
constexpr EffectParam kBackdropOwn[kBackdropCount] = {
    {"drift", 1.0f, -5.0f, 5.0f},     // gradient: how much the colour boundary wobbles (< 0: mirrored)
    {"height", 0.0f, -0.6f, 0.6f},    // aurora: where the curtains hang
    {"detail", 1.0f, 0.1f, 5.0f},     // plasma: pattern frequency
    {"height", 1.0f, -4.0f, 4.0f},    // waves: wave amplitude (< 0: mirrored)
    {"density", 1.0f, 0.0f, 5.0f},    // stars: how many
    {"size", 1.0f, 0.2f, 5.0f},       // bokeh: disc size
    {"horizon", 0.0f, -0.5f, 0.5f},   // grid: horizon height
    {"detail", 1.0f, 0.1f, 5.0f},     // clouds: noise frequency
};

// A second property of its own (empty: none).
constexpr EffectParam kBackdropOwn2[kBackdropCount] = {
    {}, {}, {}, {},
    {"clouds", 1.0f, -20.0f, 20.0f},  // stars: how fast the nebulae drift (< 0: backwards)
    {}, {}, {},
};

constexpr EffectParam kContent[kContentEffectCount][kParamsPerEffect] = {
    {{"strength", 0.6f, -5.0f, 5.0f}, {"radius", 1.0f, 0.25f, 4.0f}, {"pulse", 1.0f, 0.0f, 5.0f}, {}},  // glow (< 0: dark halo)
    {{"strength", 1.0f, -3.0f, 3.0f},  // < 0: light instead of shadow
     {"softness", 1.0f, 0.2f, 4.0f},
     {"distance", 0.5f, 0.0f, 10.0f},
     {"angle", 63.0f, -360.0f, 360.0f}},  // shadow
    {{"strength", 1.0f, -5.0f, 5.0f},  // < 0: a dark band
     {"width", 1.0f, 0.1f, 10.0f},
     {"interval", 1.0f, 0.1f, 10.0f},
     {"tilt", 0.6f, -3.0f, 3.0f}},  // shine
    {{"amplitude", 1.0f, 0.0f, 10.0f},
     {"wavelength", 1.0f, 0.1f, 10.0f},
     {"speed", 1.0f, -10.0f, 10.0f},
     {"reach", 1.0f, 0.1f, 5.0f}},  // ripple
    {{"amount", 1.0f, 0.0f, 10.0f},
     {"rate", 1.0f, 0.0f, 10.0f},
     {"split", 1.0f, -10.0f, 10.0f},  // < 0: fringes swap sides
     {"slices", 26.0f, 1.0f, 200.0f}},  // glitch
    {{},  // (the old tint: the colour is text-color's now)
     {"scanlines", 1.0f, 0.0f, 3.5f},
     {"flicker", 1.0f, 0.0f, 10.0f},
     {"wobble", 1.0f, 0.0f, 20.0f}},  // hologram
    {{"refraction", 1.0f, -10.0f, 10.0f},  // < 0: bends the other way
     {"light", 1.0f, 0.0f, 5.0f},
     {"opacity", 1.0f, 0.0f, 1.0f},
     {"tint", 0.12f, 0.0f, 1.0f}},  // glass: opacity = how much of the content becomes glass
    {{"width", 1.0f, 0.25f, 4.0f},
     {"brightness", 1.0f, -5.0f, 5.0f},  // < 0: a dark ink outline
     {"fill", 0.55f, 0.0f, 1.0f},
     {"flicker", 1.0f, 0.0f, 6.0f}},  // outline
    {{"red", 0.35f, 0.0f, 1.0f},  // the colour (written after the name: text-color #59e6ff)
     {"green", 0.9f, 0.0f, 1.0f},
     {"blue", 1.0f, 0.0f, 1.0f},
     {"amount", 1.0f, 0.0f, 1.0f}},  // text-color: how much of the content's colour it replaces
    {{"density", 1.0f, 0.0f, 2.4f},  // how many shells at a time (1 = five)
     {"size", 1.0f, 0.2f, 4.0f},     // how big the bursts are
     {},
     {}},  // fireworks
    {{"height", 1.0f, 0.1f, 5.0f},     // how high the flames reach (1 = about twice the text height)
     {"flicker", 1.0f, 0.0f, 4.0f},    // how much the tongues of fire sway and break up
     {"heat", 1.0f, 0.0f, 4.0f},       // how bright they burn
     {}},  // flame
    {{"density", 1.0f, 0.0f, 4.0f},  // how many pieces (1 = a lively shower)
     {"size", 1.0f, 0.2f, 4.0f},     // how big they are
     {"speed", 1.0f, 0.0f, 5.0f},    // how fast they fall
     {}},  // confetti
    {{"density", 1.0f, 0.0f, 3.0f},  // how many in the air (1 = steady snowfall)
     {"size", 1.0f, 0.2f, 4.0f},     // how big the flakes are
     {"speed", 1.0f, 0.0f, 5.0f},    // how fast they fall
     {"wind", 0.0f, -5.0f, 5.0f}},   // sideways drift (< 0: to the left)
};

// crawl.speed: a ::: crawl rises at its speed= times this (0 stops it).
constexpr EffectParam kCrawlSpeed = {"speed", 1.0f, 0.0f, 10.0f};

using BackdropTable = std::array<std::array<EffectParam, kBackdropParamCount>, kBackdropCount + 1>;

constexpr BackdropTable make_backdrop_table() {
    BackdropTable t{};
    for (int b = 0; b <= kBackdropCount; ++b) {
        t[b][0] = {"speed", 1.0f, -20.0f, 20.0f};  // < 0: runs backwards
        t[b][1] = {"scale", 1.0f, 0.05f, 20.0f};
        t[b][2] = {"intensity", 1.0f, 0.0f, 4.0f};
        t[b][3] = b == 0 ? EffectParam{} : kBackdropOwn[b - 1];
        t[b][4] = b == 0 ? EffectParam{} : kBackdropOwn2[b - 1];
    }
    return t;
}

constexpr BackdropTable kBackdropTable = make_backdrop_table();

int param_index(const EffectParam* params, int count, std::string_view name) {
    for (int k = 0; k < count; ++k) {
        if (!params[k].name.empty() && params[k].name == name) {
            return k;
        }
    }
    return -1;
}

}  // namespace

const EffectParam* backdrop_params(int backdrop) {
    return kBackdropTable[static_cast<std::size_t>((backdrop >= 1 && backdrop <= kBackdropCount) ? backdrop : 0)].data();
}

const EffectParam* content_effect_params(int effect) {
    static constexpr EffectParam kNone[kParamsPerEffect] = {};
    return (effect >= 1 && effect <= kContentEffectCount) ? kContent[effect - 1] : kNone;
}

EffectParams default_effect_params(int backdrop) {
    EffectParams p{};
    const EffectParam* b = backdrop_params(backdrop);
    for (int k = 0; k < kBackdropParamCount; ++k) {
        p[static_cast<std::size_t>(backdrop_slot(k))] = b[k].def;
    }
    for (int e = 1; e <= kContentEffectCount; ++e) {
        const EffectParam* c = content_effect_params(e);
        for (int k = 0; k < kParamsPerEffect; ++k) {
            p[static_cast<std::size_t>(content_effect_slot(e, k))] = c[k].def;
        }
    }
    p[kCrawlSlot] = kCrawlSpeed.def;
    return p;
}

int param_slot(const ParamRef& ref) {
    if (ref.crawl) {
        return kCrawlSlot;
    }
    return ref.backdrop ? backdrop_slot(ref.k) : content_effect_slot(ref.effect, ref.k);
}

const EffectParam& param_def(const ParamRef& ref, int backdrop) {
    if (ref.crawl) {
        return kCrawlSpeed;
    }
    return ref.backdrop ? backdrop_params(backdrop)[ref.k] : content_effect_params(ref.effect)[ref.k];
}

bool parse_param_ref(std::string_view text, ParamRef& out) {
    const std::size_t dot = text.find('.');
    if (dot == std::string_view::npos) {
        return false;
    }
    const std::string_view owner = text.substr(0, dot);
    const std::string_view name = text.substr(dot + 1);
    if (owner == "crawl") {
        if (name != kCrawlSpeed.name) {
            return false;
        }
        out = ParamRef{};
        out.crawl = true;
        return true;
    }
    if (owner == "background" || owner == "bg") {
        // Shared properties only: the fourth differs between backgrounds.
        const int k = param_index(backdrop_params(0), kBackdropParamCount, name);
        if (k < 0) {
            return false;
        }
        out = ParamRef{true, 0, k};
        return true;
    }
    const int b = backdrop_index(owner);
    if (b > 0) {
        const int k = param_index(backdrop_params(b), kBackdropParamCount, name);
        if (k < 0) {
            return false;
        }
        out = ParamRef{true, b, k};
        return true;
    }
    const int e = content_effect_index(owner);
    if (e > 0) {
        const int k = param_index(content_effect_params(e), kParamsPerEffect, name);
        if (k < 0) {
            return false;
        }
        out = ParamRef{false, e, k};
        return true;
    }
    return false;
}

std::string param_label(int slot, int backdrop) {
    if (slot == kCrawlSlot) {
        return std::format("crawl.{}", kCrawlSpeed.name);
    }
    if (slot < kParamsPerEffect || slot >= kContentSlotsEnd) {
        const int k = slot < kParamsPerEffect ? slot : kParamsPerEffect + (slot - kContentSlotsEnd);
        const std::string owner = backdrop > 0 ? std::string(backdrop_name(backdrop)) : std::string("background");
        return std::format("{}.{}", owner, backdrop_params(backdrop)[k].name);
    }
    const int e = slot / kParamsPerEffect;
    const int k = slot % kParamsPerEffect;
    return std::format("{}.{}", content_effect_name(e), content_effect_params(e)[k].name);
}

std::string effect_param_names() {
    std::string out = "background: speed scale intensity";
    for (int b = 1; b <= kBackdropCount; ++b) {
        out += std::format(", {} {}", backdrop_name(b), backdrop_params(b)[3].name);
        if (!backdrop_params(b)[4].name.empty()) {
            out += std::format(" {}", backdrop_params(b)[4].name);
        }
    }
    for (int e = 1; e <= kContentEffectCount; ++e) {
        out += std::format("; {}:", content_effect_name(e));
        const EffectParam* p = content_effect_params(e);
        for (int k = 0; k < kParamsPerEffect; ++k) {
            if (!p[k].name.empty()) {
                out += ' ';
                out += p[k].name;
            }
        }
    }
    out += std::format("; crawl: {}", kCrawlSpeed.name);
    return out;
}

}  // namespace mds
