#pragma once

#include "RoguelikeMonsterScaling.h"

namespace RoguelikeUber {
// S14 MonStats hcIdx. Each mini has its own arena; the other multi-boss
// fights can be identified by any of their participating roots.
enum class Encounter { None, Izual, Lilith, Duriel, Ancients, Tristram, DiabloClone, Lucion, Rathma };

constexpr Encounter Classify(int classId) noexcept {
    switch (classId) {
    case 706: return Encounter::Izual;
    case 707: return Encounter::Lilith;
    case 708: return Encounter::Duriel;
    case 989: case 990: case 991: return Encounter::Ancients;
    case 704: case 705: case 709: return Encounter::Tristram;
    case 789: return Encounter::DiabloClone;
    case 1112: return Encounter::Lucion;
    // S14 uses the BoneClone and PoisonClone rows for the actual Void pair.
    case 933: case 934: case 935: case 936: return Encounter::Rathma;
    default: return Encounter::None;
    }
}

struct Bonuses {
    int lifeBP;
    int damageBP;
    int ratingDefenseBP;
};

constexpr Bonuses RootBonuses(Encounter encounter) noexcept {
    switch (encounter) {
    case Encounter::Izual: case Encounter::Lilith: case Encounter::Duriel:
        return {5000, 1500, 2000};
    case Encounter::Ancients: return {10000, 2500, 3500};
    case Encounter::Tristram: return {15000, 4000, 5000};
    case Encounter::DiabloClone: return {30000, 6500, 7500};
    case Encounter::Lucion: return {40000, 8500, 10000};
    case Encounter::Rathma: return {50000, 10000, 12500};
    default: return {};
    }
}

// Call only for verified hostiles in the selected encounter. Summons,
// unlike the two Void bosses, inherit half the *extra* bonus.
constexpr Bonuses ForMonster(int selectedClassId, int monsterClassId) noexcept {
    const Encounter encounter = Classify(selectedClassId);
    if (encounter == Encounter::None) return {};
    const auto bonus = RootBonuses(encounter);
    if (Classify(monsterClassId) == encounter) return bonus;
    return {bonus.lifeBP / 2, bonus.damageBP / 2, bonus.ratingDefenseBP / 2};
}

// Apply once on the server hit after native-level normalization, not on
// weapon stats. Includes spell components and poison/burn rates, not lengths.
constexpr int ScaleHit(int raw, int depth, Bonuses bonus) noexcept {
    const int hit = RoguelikeMonsterScaling::ScaleHit(raw, depth);
    return hit > 0 && bonus.damageBP ?
        RoguelikeMonsterScaling::BoostRaw(hit, bonus.damageBP) : hit;
}
} // namespace RoguelikeUber
