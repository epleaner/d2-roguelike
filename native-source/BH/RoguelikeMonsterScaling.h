#pragma once

#include <cstdint>
#include <climits>

namespace RoguelikeMonsterScaling {
constexpr int kHitPointUnit = 256;

// The level cap ends the introductory ramp. Deeper floors add a steeper,
// bounded curve without a one-time difficulty jump.
constexpr int Ramp(int depth) noexcept {
    return depth <= 30 ? 0 : depth >= 99 ? 69 : depth - 30;
}
constexpr int EndgameBonusBP(int depth, int limitBP, int halfDepth) noexcept {
    if (depth <= 99) return 0;
    const std::int64_t extra = depth - 99;
    return static_cast<int>(extra * limitBP / (extra + halfDepth));
}

constexpr int LifeBonusBP(int depth) noexcept {
    return Ramp(depth) * 100 + EndgameBonusBP(depth, 120000, 150);
}

constexpr int DamageBonusBP(int depth) noexcept {
    if (depth <= 99) return Ramp(depth) * 50;
    // Fit a smooth saturating curve through 2x at 120 and 10x at 500,
    // relative to the weapon ramp already paid by floor 99.
    constexpr int baseline = 10000 + Ramp(99) * 50;
    const std::int64_t x = depth - 99;
    return Ramp(99) * 50 + static_cast<int>(x * baseline * 3420 / (67368 + 212 * x));
}

constexpr int BoostRaw(int raw, int bonusBP) noexcept {
    const auto value = raw + (std::int64_t(raw) * bonusBP + 5000) / 10000;
    return value > INT_MAX ? INT_MAX : static_cast<int>(value);
}

// Physical weapon stats already include the depth-99 ramp. Apply only the
// relative increase above that baseline to the complete server hit.
constexpr int ScaleHit(int raw, int depth) noexcept {
    if (raw <= 0 || depth <= 99) return raw;
    constexpr int baseline = 10000 + DamageBonusBP(99);
    const auto value = (std::int64_t(raw) * (10000 + DamageBonusBP(depth)) + baseline / 2) / baseline;
    return value > INT_MAX ? INT_MAX : static_cast<int>(value);
}

struct HitPoints {
    int currentRaw;
    int maximumRaw;
};

// Invaders inherit Normal's low base life (even less than a common Zombie).
// Give them a champion-sized floor before applying the usual depth bonuses.
constexpr void RaiseLifeFloor(HitPoints& life, int hitPoints) noexcept {
    const int floor = hitPoints * kHitPointUnit;
    if (life.maximumRaw >= floor) return;
    life.currentRaw = static_cast<int>((std::int64_t(life.currentRaw) * floor) / life.maximumRaw);
    life.maximumRaw = floor;
}

// Pre-equipment minimums. Keep the ordinary depth curve on top for life
// and physical attacks; attack rating and defense otherwise stop at level 99.
struct HireStats { int life, attackRating, defense, minDamage, maxDamage; };
constexpr HireStats HireMinimums(int depth) noexcept {
    if (depth < 80) return {};
    const int progress = depth >= 200 ? 120 : depth - 80;
    return {4800 + 60 * progress, 4000 + 50 * progress, 1200 + 25 * progress,
            45 + progress / 3, 75 + progress / 2};
}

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
