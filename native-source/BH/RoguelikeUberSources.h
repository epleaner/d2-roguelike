#pragma once

#include "RoguelikeBosses.h"
#include "RoguelikeInvaders.h"
#include "RoguelikeLoot.h"
#include "RoguelikeUber.h"
#include <random>

namespace RoguelikeUberSources {
// Exact, space-padded DWORDs, not three-character display names.
struct Reward {
    const char* code = nullptr;
    unsigned percent = 0;

    constexpr unsigned ChanceBP(int absoluteDepth) const noexcept {
        if (absoluteDepth < 60) return 0;
        return RoguelikeLoot::DepthReward(percent * 100, absoluteDepth, percent * 200);
    }
};
inline constexpr Reward Urns{"pk1 ", 35}, Fallen{"pk2 ", 35}, Smith{"pk3 ", 35};
inline constexpr Reward MapBoss{"dcbl", 25}, ActBoss{"dcso", 20}, Triple{"dcho", 10};
inline constexpr Reward Twin{"lucb", 8}, Squad{"lucc", 25}, Multiple{"lucd", 20};
inline constexpr Reward Malus{"rtmv", 25}, Chest{"rtmo", 5}, Forge{"cm2f", 10};
inline constexpr Reward Madawc{"ubaa", 10}, Talic{"ubab", 10}, Korlic{"ubac", 10};

// One shared roll on clear, never one roll per statue or ingredient.
inline constexpr const char* AncientIngredients[] = {
    Urns.code, Fallen.code, Smith.code, "dhn ", "mbr ", "bey ",
    MapBoss.code, ActBoss.code, Triple.code, Twin.code, Squad.code, Multiple.code,
    Malus.code, Chest.code, Forge.code
};
template<class Random>
const char* AncientBonus(unsigned rollBP, Random& random) {
    if (rollBP >= 500) return nullptr;
    return AncientIngredients[std::uniform_int_distribution<unsigned>(
        0, std::size(AncientIngredients) - 1)(random)];
}

constexpr Reward Sigil(RoguelikeLoot::RewardFocus focus) noexcept {
    using Focus = RoguelikeLoot::RewardFocus;
    switch (focus) {
    case Focus::Socketables: case Focus::Charms: return Madawc;
    case Focus::Equipment: case Focus::Unique: return Talic;
    case Focus::Set: case Focus::Jewelry: return Korlic;
    default: return {};
    }
}

constexpr Reward BossKill(int id) noexcept {
    if (RoguelikeUber::Classify(id) != RoguelikeUber::Encounter::None) return {};
    if (RoguelikeBosses::FinaleBit(id)) return ActBoss;
    return RoguelikeBosses::IsArenaNeutralBoss(id) ? MapBoss : Reward{};
}

inline constexpr Reward EarnedRewards[] = {Urns, Fallen, Smith, MapBoss, ActBoss, Triple,
    Twin, Squad, Multiple, Malus, Chest, Forge, Madawc, Talic, Korlic};
constexpr bool EarnedOnly(std::string_view code) noexcept {
    for (const auto& item : EarnedRewards)
        if (std::string_view(item.code, item.code[3] == ' ' ? 3 : 4) == code) return true;
    return false;
}

// Both events persist the individual claims. The transition to all claimed,
// not a later observation of a full mask, owns the single room roll.
inline bool ClaimLast(unsigned& mask, unsigned index, unsigned count) noexcept {
    const unsigned bit = 1u << index;
    if (mask & bit) return false;
    mask |= bit;
    return mask == (1u << count) - 1;
}

// A squad can include reinforcements. A Twin earns its own roll even if
// construction of a subsequent invader fails. Never infer membership by class.
struct Invaders {
    struct Member { std::uint32_t id; int actor; };
    std::array<Member, 2 + RoguelikeInvaders::SquadSize(170)> members{};
    unsigned count = 0, remaining = 0;

    bool Register(std::uint32_t id, int actor) noexcept {
        if (!id || count == members.size()) return false;
        for (unsigned i = 0; i < count; ++i)
            if (members[i].id == id) return false;
        members[count++] = {id, actor};
        return true;
    }

    Reward Claim(std::uint32_t id, int actor) noexcept {
        if (!id) return {};
        for (unsigned i = 0; i < count; ++i) {
            auto& member = members[i];
            if (member.id != id || member.actor != actor) continue;
            member.id = 0;
            if (RoguelikeInvaders::IsHero(actor)) return Twin;
            if (remaining && --remaining == 0) return Squad;
            break;
        }
        return {};
    }
};
} // namespace RoguelikeUberSources
