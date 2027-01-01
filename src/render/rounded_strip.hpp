#pragma once

#include <algorithm>
#include <array>
#include "core/types.hpp"

namespace cocoon::rounded {

// One quarter of a unit circle. Use shared endpoints and mirror the samples
// to avoid gaps, alpha overdraw and per-frame trigonometry on the Vita CPU.
inline constexpr std::array<Vec2,9> arc{{
    {0,1}, {.195090f,.980785f}, {.382683f,.923880f}, {.555570f,.831470f},
    {.707107f,.707107f}, {.831470f,.555570f}, {.923880f,.382683f},
    {.980785f,.195090f}, {1,0}
}};
inline constexpr int fill_count = 4 * arc.size();
inline constexpr int outline_count = 8 * arc.size() + 2;

inline float radius(Rect r, float requested) {
    return std::clamp(requested, 0.f, std::max(0.f, .5f * std::min(r.w,r.h)));
}

// Consecutive left/right pairs from top to bottom form a single triangle strip.
template<class Emit>
void fill(Rect r, float rad, Emit emit) {
    rad = radius(r, rad);
    auto row = [&](Vec2 a, bool lower) {
        float inset = rad * (1.f - a.x);
        float offset = rad * (1.f - a.y);
        float y = lower ? r.y + r.h - offset : r.y + offset;
        emit(r.x + inset, y);
        emit(r.x + r.w - inset, y);
    };
    for (auto a : arc) row(a, false);
    for (auto i = arc.rbegin(); i != arc.rend(); ++i) row(*i, true);
}

template<class Emit>
void outline(Rect r, float rad, float thickness, Emit emit) {
    rad = radius(r, rad);
    float t = radius(r, thickness);
    float inner = std::max(0.f, rad - t);
    auto pair = [&](int corner, Vec2 a) {
        bool left = corner == 0 || corner == 3;
        bool top = corner < 2;
        float x = left ? r.x : r.x + r.w;
        float y = top ? r.y : r.y + r.h;
        float dx = left ? 1.f : -1.f;
        float dy = top ? 1.f : -1.f;
        emit(x + dx * rad * (1.f-a.x), y + dy * rad * (1.f-a.y));
        emit(x + dx * (t + inner * (1.f-a.x)), y + dy * (t + inner * (1.f-a.y)));
    };
    for (int corner = 0; corner < 4; ++corner) {
        if (corner % 2) {
            for (auto a : arc) pair(corner, a);
        } else {
            for (auto i = arc.rbegin(); i != arc.rend(); ++i) pair(corner, *i);
        }
    }
    pair(0, arc.back());
}

}  // namespace cocoon::rounded
