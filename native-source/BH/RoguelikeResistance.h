#pragma once
#include <cstdint>

namespace RoguelikeResistance {
constexpr int kNormalPenalty = 0;
constexpr int kNightmarePenalty = -40;
constexpr int kHellPenalty = -100;

constexpr int RunPenalty(int depth) noexcept {
    // Two points per floor, centered on the old difficulty transitions.
    if (depth <= 30) return kNormalPenalty;
    if (depth >= 80) return kHellPenalty;
    return -2 * (depth - 30);
}

constexpr int DifficultyPenalty(int difficulty) noexcept {
    switch (difficulty) {
    case 1: return kNightmarePenalty;
    case 2: return kHellPenalty;
    default: return kNormalPenalty;
    }
}

constexpr int AdditionalPenalty(int depth, int difficulty) noexcept {
    const int target = RunPenalty(depth);
    const int current = DifficultyPenalty(difficulty);
    return target < current ? target - current : 0;
}

constexpr int DecodeMonsterResistanceWord(std::uint16_t value) noexcept {
    return value <= 0x7fff ? static_cast<int>(value) :
        static_cast<int>(value) - 0x10000;
}

// Raise the base, not the cursed value. Never create an immunity or lower
// an existing resistance. Negative Hell bases still retain a relative weakness.
constexpr int MonsterBonus(bool physical, int depth, int hell, std::int64_t effective) noexcept {
    if (depth <= 60 || effective >= 99 || hell >= 75) return 0;
    int bonus = 0;
    if (physical) {
        const int floor = depth <= 120 ? depth - 60 :
            depth >= 180 ? 75 : 60 + (depth - 120) / 4;
        if (hell >= floor) return 0;
        bonus = floor - hell;
    } else {
        if (depth <= 99) return 0;
        const std::int64_t extra = depth - 99;
        bonus = static_cast<int>((75 - hell) * extra / (extra + 50));
    }
    return effective + bonus > 99 ? static_cast<int>(99 - effective) : bonus;
}
constexpr bool InterpolateMonsterResistance(int normal, int nightmare, int hell,
    int depth, int& value) noexcept {
    if (depth < 1 || depth > 99 || normal < -32768 || normal > 32767 ||
        nightmare < -32768 || nightmare > 32767 ||
        hell < -32768 || hell > 32767) return false;

    int start{}, end{}, startDepth{}, endDepth{};
    if (depth <= 40) {
        start = normal;
        end = nightmare;
        startDepth = 1;
        endDepth = 40;
    } else if (depth <= 60) {
        start = nightmare;
        end = hell;
        startDepth = 40;
        endDepth = 60;
    } else {
        value = hell;
        return true;
    }

    const std::int64_t numerator =
        (std::int64_t(end) - start) * (depth - startDepth);
    const std::int64_t denominator = endDepth - startDepth;
    const std::int64_t half = denominator / 2;
    const std::int64_t offset = numerator >= 0 ?
        (numerator + half) / denominator :
        -((-numerator + half) / denominator);
    value = start + static_cast<int>(offset);
    return true;
}
} // namespace RoguelikeResistance
