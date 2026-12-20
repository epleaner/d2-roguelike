#pragma once

#include <cstdint>
#include <climits>

namespace RoguelikeMonsterScaling {
constexpr int kHitPointUnit = 256;

// The first 100 extra floors add 80% life and 37.5% damage. Diminishing
// returns keep the multipliers below 5x and 2.5x even on very deep saves.
constexpr int EndgameBonusBP(int depth, int limitBP, int halfDepth) noexcept {
    if (depth <= 99) return 0;
    const std::int64_t extra = depth - 99;
    return static_cast<int>(extra * limitBP / (extra + halfDepth));
}

constexpr int LifeBonusBP(int depth) noexcept {
    return EndgameBonusBP(depth, 40000, 400);
}

constexpr int DamageBonusBP(int depth) noexcept {
    return EndgameBonusBP(depth, 15000, 300);
}

constexpr int BoostRaw(int raw, int bonusBP) noexcept {
    const auto value = raw + (std::int64_t(raw) * bonusBP + 5000) / 10000;
    return value > INT_MAX ? INT_MAX : static_cast<int>(value);
}

struct HitPoints {
    int currentRaw;
    int maximumRaw;
};

constexpr bool ScaleHitPoints(int nativeLevel, int zoneLevel,
    int currentRaw, int maximumRaw, HitPoints& scaled) noexcept {
    if (nativeLevel < 1 || nativeLevel > 65535 || zoneLevel < 1 ||
        zoneLevel > 99 || maximumRaw < kHitPointUnit || currentRaw < 0 ||
        currentRaw > maximumRaw) return false;

    const std::int64_t maximum =
        (std::int64_t(maximumRaw) * zoneLevel + nativeLevel / 2) / nativeLevel;
    const std::int64_t current =
        (std::int64_t(currentRaw) * zoneLevel + nativeLevel / 2) / nativeLevel;
    if (maximum < 0 || maximum > INT_MAX || current < 0 || current > maximum)
        return false;

    const std::int64_t boundedMaximum =
        maximum < kHitPointUnit ? kHitPointUnit : maximum;
    const std::int64_t boundedCurrent = currentRaw == 0 ? 0 :
        (current < kHitPointUnit ? kHitPointUnit :
         current > boundedMaximum ? boundedMaximum : current);
    scaled = {static_cast<int>(boundedCurrent),
              static_cast<int>(boundedMaximum)};
    return true;
}
} // namespace RoguelikeMonsterScaling
