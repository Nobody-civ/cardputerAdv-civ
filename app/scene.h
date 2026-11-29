// The animated "window onto your civilization" on the main screen: a little scene whose scenery, clothes, tools and
// machines change with the current era, with villagers who walk, work, guard and study. It is a pure function of the
// clock (no stored state), so it is deterministic, free to call every frame and trivial to test.
#pragma once
#include <cstdint>
#include <vector>
#include "../core/types.h"
#include "gfx.h"

namespace cz {

// Draws into the rectangle (x, y, w, h). era 0..11, nowMs = any monotonic ms clock, seed makes each civilization's
// villagers behave a little differently, pop scales how many villagers are out and about (2..6).
void drawScene(Canvas& c, int x, int y, int w, int h, int era, uint32_t nowMs, uint32_t seed, int pop);

// Runs a small scene program (bytes) inside the rectangle. This is a generic interpreter: what it draws is decided
// entirely by the program. Malformed programs stop early and never draw outside.
void drawScript(Canvas& c, int x, int y, int w, int h, const std::vector<uint8_t>& script, uint32_t nowMs);

const std::vector<uint8_t>& collectiveScript();   // the scene shown to a people that has joined the collective

int sceneActorCount(int pop);   // exposed for tests

}  // namespace cz
