// Alert sounds, synthesized in code (no sound files, no licensing). 16-bit mono PCM.
#pragma once
#include <cstdint>
#include <vector>
#include "../core/types.h"

namespace cz {

constexpr int kToneRate = 22050;

// Distinct sound per alert kind: Milestone = rising arpeggio, Discovery = two bright pings,
// Alliance = warm chord, Danger = low falling buzz. volume 0..3.
std::vector<int16_t> makeTone(EventKind kind, int volume);

// Minimal RIFF/WAVE container (44-byte header, PCM 16-bit mono).
std::vector<uint8_t> wavFile(const std::vector<int16_t>& pcm, int rate = kToneRate);

}  // namespace cz
