#pragma once

#include "MerchantQuality.h"
#include "RoguelikeBosses.h"
#include "RoguelikeLoot.h"
#include <random>

namespace RoguelikeEssences {
inline constexpr unsigned kPrice = 1000000;
inline constexpr std::array<const char*, 4> kCodes = {"tes ", "ceh ", "bet ", "fed "};
constexpr std::uint32_t Code(unsigned index) {
    const char* code = kCodes[index];
    return MerchantQuality::ItemTypeCode(code[0], code[1], code[2], ' ');
}
constexpr unsigned Mask(std::uint32_t code) {
    for (unsigned i = 0; i < kCodes.size(); ++i)
        if (code == Code(i)) return 1u << i;
    return 0;
}
constexpr const char* BossCode(int selected, int actual, int absoluteDepth, unsigned roll) {
    if (selected != actual || absoluteDepth < RoguelikeBosses::ActBossMinimum(actual) ||
        roll >= RoguelikeLoot::DepthReward(15, absoluteDepth, 100))
        return nullptr;
    switch (actual) {
    case 156: case 211: return kCodes[0];
    case 242: return kCodes[1];
    case 243: return kCodes[2];
    case 544: return kCodes[3];
    default: return nullptr;
    }
}
// The loaded checkpoint retains these fields, unlike tick counts and unit GUIDs.
inline std::minstd_rand Random(std::string_view character, int area, int absoluteDepth, int boss) {
    std::uint32_t hash = 2166136261u;
    for (unsigned char ch : character) hash = (hash ^ ch) * 16777619u;
    hash = (hash ^ area) * 16777619u;
    hash = (hash ^ absoluteDepth) * 16777619u;
    return std::minstd_rand((hash ^ boss) * 16777619u);
}
constexpr unsigned MarketChoice(unsigned owned, unsigned draw) {
    unsigned missing = 0;
    for (unsigned i = 0; i < kCodes.size(); ++i)
        if (!(owned & (1u << i))) ++missing;
    if (!missing) return draw % 4;
    draw %= missing;
    for (unsigned i = 0; ; ++i) {
        if (owned & (1u << i)) continue;
        if (draw == 0) return i;
        --draw;
    }
}
constexpr int MarketPage(MerchantQuality::Merchant role) {
    using MerchantQuality::Merchant;
    switch (role) {
    case Merchant::Akara: case Merchant::Charsi: case Merchant::Runeword: return 3;
    case Merchant::Craft: return 0;
    case Merchant::ClassSpecialist: case Merchant::Gheed: return 1;
    default: return -1;
    }
}
struct MarketOffer {
    std::uint32_t npcId = 0;
    std::uint32_t itemId = 0;
    unsigned index = 0;
    bool stocked = false;
};
constexpr std::uint64_t QuoteId(std::uint32_t vendor, std::uint32_t itemId) {
    return (std::uint64_t(vendor) << 32) | itemId;
}
} // namespace RoguelikeEssences
