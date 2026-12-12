#pragma once

// Tunable properties of the animated backgrounds and content effects: their names, defaults and
// ranges, for the deck parser and the key bindings. Where each value travels: effect_slots.hpp.

#include "effect_slots.hpp"

#include <string>
#include <string_view>

namespace mds {

struct EffectParam {
    std::string_view name;  // empty: the slot is unused
    float def = 0;
    float min = 0;
    float max = 0;
};

// The properties of background `backdrop` (1-based, see backdrop_index()) or content effect
// `effect` (1-based, see content_effect_index()): kBackdropParamCount and kParamsPerEffect
// entries.
const EffectParam* backdrop_params(int backdrop);
const EffectParam* content_effect_params(int effect);

// Defaults: content effects' own, and `backdrop`'s (0: none) in slots 0..3.
EffectParams default_effect_params(int backdrop);

// "glow.radius", "aurora.height", "background.speed": which property it names. `backdrop`, if
// true, means a background property (k of whatever background the slide has, `effect` names
// the background it was written for or is 0 for "background."); else a content effect's.
struct ParamRef {
    bool backdrop = false;
    int effect = 0;  // 1-based backdrop or content effect index
    int k = 0;
    bool crawl = false;  // crawl.speed (then the others are unused)
};
bool parse_param_ref(std::string_view text, ParamRef& out);
// The slot a property is kept in, and its definition (`backdrop`: the slide's background).
int param_slot(const ParamRef& ref);
const EffectParam& param_def(const ParamRef& ref, int backdrop);
// The property a slot holds, as "glow.radius" (the background's under its name, if any).
std::string param_label(int slot, int backdrop);
// Every property, for --help and error messages: "glow: strength radius pulse; ...".
std::string effect_param_names();

}  // namespace mds
