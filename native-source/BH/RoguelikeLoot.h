#pragma once

#include <cstdint>
#include <array>
#include <bitset>
#include <climits>
#include <string_view>

namespace RoguelikeLoot {
constexpr std::uint32_t kBasisPoints = 10000;

// Apply once per reward axis, after the ordinary level and MF calculation.
// Depth 199 doubles the base; at extreme depths the bonus approaches 2x.
constexpr unsigned DepthReward(unsigned value, int absoluteDepth, unsigned ceiling) noexcept {
    if (value >= ceiling) return ceiling;
    if (absoluteDepth <= 99) return value;
    const std::uint64_t extra = absoluteDepth - 99;
    const auto result = value + 2ULL * value * extra / (extra + 100);
    return result >= ceiling ? ceiling : static_cast<unsigned>(result);
}

constexpr bool NativeRuneCode(const char* code) noexcept {
    return code[0] == 'r' && code[1] >= '0' && code[1] <= '3' &&
        code[2] >= '0' && code[2] <= '9' && (code[3] == ' ' || code[3] == '\0');
}

constexpr bool DropsEarlyManaPotion(int runDepth, std::uint32_t roll) noexcept {
    return runDepth >= 1 && runDepth <= 10 &&
        roll < static_cast<unsigned>(11 - runDepth) * 250u;
}
constexpr std::uint32_t kDropFlagNeverEthereal = 0x02;
constexpr std::uint32_t kDropFlagNoSockets = 0x08;
constexpr std::uint32_t kDropFlagAlwaysSockets = 0x10;
constexpr bool KeepCombatDrop(bool designatedBoss, std::uint32_t roll) noexcept {
    return designatedBoss || roll < 7500u;
}
// MF improves only the rewards that a zone already permits. +200 MF gives
// half the available bonus; even extreme MF cannot double the base chance.
constexpr unsigned WithMagicFind(unsigned chance, int magicFind) noexcept {
    if (magicFind <= 0) return chance;
    return chance + static_cast<unsigned>(
        std::uint64_t(chance) * magicFind / (std::uint64_t(magicFind) + 200));
}
constexpr int EquipmentDropQuality(int depth, std::uint32_t roll,
    int magicFind = 0, unsigned rewardBonusBP = 0) noexcept {
    const unsigned steps = depth < 1 ? 0u : depth > 46 ? 45u : unsigned(depth - 1);
    const unsigned baseRare = 3800u + 2200u * steps / 45u;
    // Map points upgrade magic rolls to rare, after the usual MF adjustment.
    unsigned rare = (baseRare + WithMagicFind(baseRare, magicFind)) / 2;
    const unsigned normal = 3000u - 2600u * steps / 45u;
    // Convert a quarter of the remaining magic rolls at 199, approaching half.
    if (depth > 99 && rare < kBasisPoints - normal) {
        const unsigned magic = kBasisPoints - normal - rare;
        rare += (DepthReward(magic, depth, 3 * kBasisPoints) - magic) / 4;
        // Leave room for the full five-point map bonus without consuming normal drops.
        if (rare > 9000) rare = 9000;
    }
    return roll < rare + rewardBonusBP ? 6 : roll < kBasisPoints - normal ? 4 : 2;
}
constexpr std::uint32_t DropGenerationFlags(bool forceSockets) noexcept {
    return kDropFlagNeverEthereal |
        (forceSockets ? kDropFlagAlwaysSockets : kDropFlagNoSockets);
}
// The run stays on Normal. Progress the reward cap independently of difficulty.
constexpr unsigned RewardSocketCap(int itemLevel) noexcept {
    if (itemLevel <= 25) return 3;
    if (itemLevel <= 40) return 4;
    return itemLevel < 65 ? 5 : 6;
}
// Only weight rows that already passed the socket and level gates.
constexpr unsigned SocketBaseTickets(int level, unsigned maximum, std::string_view type) noexcept {
    if (level <= 25) {
        const bool bow = type == "bow " || type.substr(0, type.find('\0')) == "bow";
        return type == "tors" || type == "staf" || bow || type == "xbow" ? 2 : 1;
    }
    if (maximum < 4) return 1;
    return type == "mace" || type == "shie" || type == "staf" ? 3 : 1;
}
constexpr unsigned RewardSocketCount(int level, unsigned maximum, std::uint32_t roll) noexcept {
    if (maximum <= 2) return maximum;
    if (level <= 25) return roll % 5 == 0 ? 3 : 2;
    return 2 + roll % (maximum - 1);
}
constexpr unsigned ScaledTier(int level, unsigned tierCount,
    std::uint32_t roll) noexcept {
    if (!tierCount) return 0;
    const unsigned clamped = level < 1 ? 1u :
        level > 99 ? 99u : static_cast<unsigned>(level);
    const std::uint64_t progress = std::uint64_t(clamped - 1) *
        (tierCount - 1) * kBasisPoints / 98u;
    const unsigned lower = static_cast<unsigned>(progress / kBasisPoints);
    const unsigned upperWeight = static_cast<unsigned>(progress % kBasisPoints);
    const unsigned sample = roll < kBasisPoints ? roll : kBasisPoints - 1;
    return lower + (lower + 1 < tierCount && sample < upperWeight ? 1u : 0u);
}
// Gate Flawless on actual depth, before accelerating the Perfect curve.
constexpr unsigned GemRewardTier(int depth, std::uint32_t roll, bool socketables = false) noexcept {
    if (depth < 15) return 2;
    const int level = socketables ? (depth >= 35 ? 99 : 1 + 98 * (depth - 1) / 34) : depth;
    return ScaledTier(level, 5, roll) == 4 ? 4u : 3u;
}
constexpr unsigned SocketablesGemTier(int depth, std::uint32_t roll) noexcept {
    return GemRewardTier(depth, roll, true);
}
// Full-pool basis points. Six tickets per basis point split even Pul–Mal
// and Ber–Jah exactly. A partially unlocked band contributes only its share.
constexpr std::array<unsigned, 33> RuneTickets(bool specialist) noexcept {
    struct Band { unsigned lastRank, ordinary, boosted; };
    constexpr Band bands[] = {
        {10, 2500, 1500}, // El–Thul
        {15, 2000, 1500}, // Amn–Hel
        {20, 2200, 1800}, // Io–Lem
        {23, 1500, 1800}, // Pul–Mal
        {25,  800, 1200}, // Ist–Gul
        {27,  618, 1386}, // Vex–Ohm
        {29,  300,  670}, // Lo–Sur
        {31,   80,  140}, // Ber–Jah
        {33,    2,    4}, // Cham–Zod
    };
    std::array<unsigned, 33> tickets{};
    unsigned tier = 0;
    for (const auto& band : bands) {
        const unsigned share = 6 * (specialist ? band.boosted : band.ordinary) /
            (band.lastRank - tier);
        while (tier < band.lastRank) tickets[tier++] = share;
    }
    return tickets;
}
constexpr auto kRuneTickets = RuneTickets(false);
constexpr auto kSpecialistRuneTickets = RuneTickets(true);
using RuneBases = std::array<int, 33>;
constexpr unsigned WeightedRuneTier(unsigned ceiling, std::uint32_t selectionRoll,
    const std::array<unsigned, 33>& tickets, const RuneBases* bases,
    int absoluteDepth) noexcept {
    // Boost Vex and above, never substituting above the unlocked ceiling
    // or reviving missing compiled rows.
    const auto weight = [&](unsigned tier) {
        if (bases && (*bases)[tier] < 0) return 0u;
        return tier < 25 ? tickets[tier] :
            DepthReward(tickets[tier], absoluteDepth, 3 * kBasisPoints);
    };
    unsigned total = 0;
    for (unsigned tier = 0; tier <= ceiling; ++tier) total += weight(tier);
    if (!total) return tickets.size();
    unsigned sample = selectionRoll % total;
    for (unsigned tier = 0; tier < ceiling; ++tier) {
        const unsigned share = weight(tier);
        if (sample < share) return tier;
        sample -= share;
    }
    return ceiling;
}
// Bring the starter band forward without advancing Amn or later ranks.
constexpr unsigned StarterRuneCeiling(int level, std::uint32_t roll, unsigned normal) noexcept {
    if (level <= 5 || normal >= 9) return normal;
    const unsigned starter = ScaledTier(5 + 2 * (level - 5), 33, roll);
    if (starter >= 9) return 9;
    return starter > normal ? starter : normal;
}
// Double progression after 65 through Jah only. Cham and Zod keep their
// original unlocks, including the specialist's one-rank advantage.
constexpr unsigned RuneCeiling(int level, std::uint32_t roll, bool specialist) noexcept {
    const unsigned normal = ScaledTier(level, 33, roll) + unsigned(specialist);
    if (normal >= 30) return normal < 33 ? normal : 32;
    if (level <= 65) return StarterRuneCeiling(level, roll, normal);
    const unsigned accelerated = ScaledTier(65 + 2 * (level - 65), 33, roll) + unsigned(specialist);
    return accelerated < 30 ? accelerated : 30;
}
constexpr unsigned RuneTierForRoll(int level, std::uint32_t ceilingRoll,
    std::uint32_t selectionRoll, const RuneBases* bases = nullptr,
    int absoluteDepth = 0) noexcept {
    return WeightedRuneTier(RuneCeiling(level, ceilingRoll, false), selectionRoll,
        kRuneTickets, bases, absoluteDepth);
}
constexpr unsigned SocketablesRuneTierForRoll(int itemLevel,
    std::uint32_t ceilingRoll, std::uint32_t selectionRoll,
    const RuneBases* bases = nullptr, int absoluteDepth = 0) noexcept {
    return WeightedRuneTier(RuneCeiling(itemLevel, ceilingRoll, true), selectionRoll,
        kSpecialistRuneTickets, bases, absoluteDepth);
}
constexpr unsigned CharmSizeForRewardIndex(unsigned index) noexcept {
    return index % 3u + 1u;
}
constexpr unsigned SocketTypeMaximum(int itemLevel, unsigned maxAt1,
    unsigned maxAt25, unsigned maxAt40) noexcept {
    return itemLevel <= 25 ? maxAt1 : itemLevel <= 40 ? maxAt25 : maxAt40;
}
constexpr unsigned MaximumSockets(unsigned baseMaximum,
    unsigned itemTypeMaximum, unsigned rewardMaximum,
    unsigned inventoryArea) noexcept {
    const unsigned typeLimit = baseMaximum < itemTypeMaximum ?
        baseMaximum : itemTypeMaximum;
    const unsigned nativeLimit = typeLimit < rewardMaximum ?
        typeLimit : rewardMaximum;
    return nativeLimit < inventoryArea ? nativeLimit : inventoryArea;
}
constexpr int RewardItemLevel(int monsterLevel, int zoneDepth,
    bool testZone) noexcept {
    return testZone && zoneDepth >= 1 && zoneDepth <= 99 ?
        zoneDepth : monsterLevel;
}
// Move named-item probability into ordinary rares, not extra slots.
constexpr unsigned kTreasureFallenRunePercent = 36;
enum class ChestReward : std::uint8_t { Unique, Set, Rare, Magic };
constexpr ChestReward ChestRewardForRoll(std::uint32_t roll, int absoluteDepth = 0) noexcept {
    const unsigned sample = roll % kBasisPoints;
    if (sample < DepthReward(100, absoluteDepth, kBasisPoints)) return ChestReward::Unique;
    if (sample < DepthReward(300, absoluteDepth, kBasisPoints)) return ChestReward::Set;
    if (sample < DepthReward(4000, absoluteDepth, kBasisPoints)) return ChestReward::Rare;
    return ChestReward::Magic;
}
constexpr unsigned kChestMaximumRewards = 3;
constexpr unsigned kTreasureChests = 5;
using ChestProgress = std::array<bool, kTreasureChests>;
// Older saves can contain five unique IDs per chest.
constexpr unsigned kMaximumChestUniqueIds = kTreasureChests * 5;
constexpr int kChestMaximumGoldPiles = 3;
constexpr int DroppedGold(int amount) noexcept {
    return amount > 1 ? amount / 2 : amount;
}
// Roll the original range before halving so odd endpoints and seeds stay exact.
constexpr int ChestGoldRollMinimum(int runDepth) noexcept {
    const int progress = runDepth <= 1 ? 0 : runDepth >= 99 ? 98 : runDepth - 1;
    return 5000 + static_cast<int>(995000LL * progress * progress / (98 * 98));
}
// Regular chest drops are independent of this extra reward.
enum class ChestReroll : std::uint8_t { None, Talisman, Edict };
constexpr ChestReroll ChestRerollForRoll(std::uint32_t roll, int absoluteDepth = 0) noexcept {
    const auto sample = roll % kBasisPoints;
    return sample < DepthReward(1000, absoluteDepth, kBasisPoints) ? ChestReroll::Talisman :
        sample < DepthReward(4000, absoluteDepth, kBasisPoints) ? ChestReroll::Edict : ChestReroll::None;
}
constexpr unsigned kBossMaximumRewards = 2;
constexpr unsigned kMirrorOneIn = 670;
constexpr unsigned kVialOneIn = 650;
constexpr int kMirrorBossDepth = 65;
constexpr unsigned BossUniqueChance(int magicFind) noexcept {
    return WithMagicFind(2500, magicFind);
}
constexpr bool BossDropsTalisman(std::uint32_t roll, int absoluteDepth = 0) noexcept {
    return roll < DepthReward(4000, absoluteDepth, kBasisPoints);
}
constexpr int kBossShardMinimum = 2;
constexpr int kBossShardMaximum = 4;
constexpr unsigned kSanctuaryMaximumRejuvenations = 10;
constexpr unsigned kMaximumChestRewardIds = kSanctuaryMaximumRejuvenations;
// Shard stack, scroll, and Vial can all accompany the first claim.
static_assert(kMaximumChestRewardIds >= kChestMaximumRewards + kChestMaximumGoldPiles + 3);
constexpr bool SanctuaryFullRejuvenation(int playerLevel,
    std::uint32_t roll) noexcept {
    return playerLevel >= 65 ||
        (playerLevel > 1 && roll % 64u < static_cast<unsigned>(playerLevel - 1));
}
constexpr bool InsideRoomMargin(int x, int y, int minX, int minY,
    int maxX, int maxY, int margin) noexcept {
    return margin >= 0 && minX <= maxX && minY <= maxY &&
        std::int64_t(x) - minX >= margin &&
        std::int64_t(maxX) - x >= margin &&
        std::int64_t(y) - minY >= margin &&
        std::int64_t(maxY) - y >= margin;
}
// Drop tiers follow zone item level; starter rewards must remain equippable.
constexpr bool RewardBaseLevelsEligible(int baseLevel, int requiredLevel,
    int itemLevel, int playerLevel, bool starter,
    bool ignoreBaseLevel = false) noexcept {
    return (ignoreBaseLevel || baseLevel <= itemLevel) &&
        (!starter || requiredLevel <= playerLevel);
}
enum class NamedRewardSource : std::uint8_t { Other, Dedicated, PremiumBoss };
// One bit per compiled SetItems row, not per base (or inventory slot).
using SetDiscoveries = std::bitset<32768>;

constexpr unsigned NamedLevelWeight(int depth, int baseLevel, int rowLevel) noexcept {
    const int level = baseLevel > rowLevel ? baseLevel : rowLevel;
    const int age = depth - level;
    // Concentrate late rolls near first eligibility, not the final room.
    if (level >= 65 && age < 5) return 300;
    if (age <= 10) return 100;
    if (age <= 20) return 75;
    if (age <= 30) return 40;
    return age <= 40 ? 15 : 5;
}

// S14 UniqueItems index keys, not localized labels or shared base codes.
constexpr unsigned UniqueChaseWeight(std::string_view name) noexcept {
    name = name.substr(0, name.find('\0'));
    if (name == "Tyrael's Might") return 1;
    if (name == "Windforce" || name == "Griffon's Eye" || name == "Deaths's Web" ||
        name == "Arachnid Mesh" || name == "Frozen Sorrow" || name == "Doom's Finger")
        return 5;
    if (name == "Harlequin Crest") return 7;
    return 10;
}
// Level zero is reserved for quest rows. Dedicated drops may precede equip level.
constexpr bool RewardNamedLevelsEligible(int rowLevel, int requiredLevel,
    int itemLevel, int playerLevel, bool dedicatedReward) noexcept {
    return rowLevel > 0 && rowLevel <= itemLevel &&
        requiredLevel <= (dedicatedReward ? itemLevel : playerLevel);
}
// Sparse armor families compete with dozens of weapon bases. Reweight
// existing ordinary rares, never named rows or the number of drops.
constexpr unsigned OrdinaryBaseTickets(int quality, int itemLevel, std::string_view type) noexcept {
    if (quality != 6 || itemLevel > 45) return 1;
    if (type == "ring") return 2;
    if (type == "boot" || type == "glov" || type == "belt")
        return itemLevel <= 30 ? 4 : 2;
    return 1;
}
// Keep the elite band open once item levels outgrow the S14 base table.
constexpr int RewardBaseLevelFloor(int itemLevel,
    int highestEligibleBaseLevel, bool equipment, bool starter) noexcept {
    if (!equipment || starter || itemLevel <= 11) return 0;
    const int preferred = itemLevel >= 85 ? 75 : itemLevel - 10;
    return highestEligibleBaseLevel >= 0 &&
            highestEligibleBaseLevel < preferred ?
        highestEligibleBaseLevel : preferred;
}
constexpr bool IsValidWssCorruptionMarker(int marker) noexcept {
    return marker >= 2 && marker <= 92;
}
constexpr bool IsCertainWssPropertyChance(int chance) noexcept {
    return chance == 0 || chance >= 100;
}
constexpr int kWssUseItemOutputType = 254;
constexpr int kWssItemOutputType = 252;
constexpr int kWssCorruptorValue = 1001;
// PD2 S14's native desecration selector samples rand() % 149 + 851.
constexpr int kDesecrationRollMinimum = 851;
constexpr int kDesecrationRollMaximum = 999;
constexpr bool IsWssBaseCode(const char (&code)[4]) noexcept {
    return code[0] == 'w' && code[1] == 's' && code[2] == 's' &&
        (code[3] == ' ' || code[3] == '\0');
}
constexpr bool IsValidWssCorruptionOutput(int outputType, int quality,
    int marker, int corruptor, int effectCount,
    bool allChancesCertain) noexcept {
    return outputType == kWssUseItemOutputType && quality == 0 &&
        IsValidWssCorruptionMarker(marker) &&
        corruptor == kWssCorruptorValue && effectCount > 0 &&
        allChancesCertain;
}
// The WSS pre-roll uses a ranged corruptnum; 1001 is applied by its outcome.
constexpr bool IsValidWssCorruptnumOutput(int outputType, int quality,
    int propertyCount, int markerCount, int corruptorCount,
    int effectCount, int corruptor, int minimum, int maximum,
    bool allChancesCertain) noexcept {
    return outputType == kWssUseItemOutputType && quality == 0 &&
        propertyCount == 1 && markerCount == 0 && corruptorCount == 1 &&
        effectCount == 0 && corruptor == -1 && minimum >= 1 &&
        maximum <= 1000 && minimum <= maximum && allChancesCertain;
}
constexpr bool IsValidWssRandomizerItemReturn(int outputType, int itemId,
    int quality, int expectedWssId, int quantity,
    int thirdOutputType) noexcept {
    return outputType == kWssItemOutputType && expectedWssId >= 0 &&
        itemId == expectedWssId && quality == 0 && quantity == 1 &&
        thirdOutputType == 0;
}
struct WssInputFacts {
    std::uint16_t flags;
    std::uint8_t requiredQuality;
    std::uint8_t actualQuality;
    bool codeMatches;
    bool typeMatches;
    bool uniqueIdMatches;
    bool quantityMatches;
    bool socketed;
    bool ethereal;
    bool runeword;
    bool normalTier;
    bool exceptionalTier;
    bool eliteTier;
    bool upgradedCodeMatches;
};
constexpr bool WssInputMatches(const WssInputFacts& input) noexcept {
    if (input.flags & 0xf000) return false;
    if ((input.flags & 0x001) && !input.codeMatches) return false;
    if ((input.flags & 0x002) && !input.typeMatches) return false;
    if (input.requiredQuality &&
        input.actualQuality != input.requiredQuality) return false;
    if (!input.quantityMatches) return false;
    if ((input.flags & 0x004) && input.socketed) return false;
    if ((input.flags & 0x008) && !input.socketed) return false;
    if ((input.flags & 0x010) && !input.ethereal) return false;
    if ((input.flags & 0x020) && input.ethereal) return false;
    if ((input.flags & 0x040) && !input.uniqueIdMatches) return false;
    if ((input.flags & 0x080) && !input.upgradedCodeMatches) return false;
    if ((input.flags & 0x100) && !input.normalTier) return false;
    if ((input.flags & 0x200) && !input.exceptionalTier) return false;
    if ((input.flags & 0x400) && !input.eliteTier) return false;
    if ((input.flags & 0x800) && input.runeword) return false;
    return true;
}
constexpr unsigned WssThresholdWeight(int previousThreshold, int threshold,
    int rollMinimum, int rollMaximum) noexcept {
    if (rollMinimum > rollMaximum) return 0;
    const int first = previousThreshold + 1 > rollMinimum ?
        previousThreshold + 1 : rollMinimum;
    const int last = threshold < rollMaximum ? threshold : rollMaximum;
    return last < first ? 0u :
        static_cast<unsigned>(last - first + 1);
}
constexpr int WssThresholdCoverage(int previousThreshold,
    int threshold) noexcept {
    return threshold > previousThreshold ? threshold : previousThreshold;
}
constexpr bool WssUniqueIdExcluded(int uniqueId, const int* excluded,
    unsigned count) noexcept {
    if (!excluded) return false;
    for (unsigned index = 0; index < count; ++index)
        if (excluded[index] == uniqueId) return true;
    return false;
}
constexpr unsigned StartingDurability(unsigned maximum,
    std::uint32_t roll) noexcept {
    const unsigned minimum = maximum / 2u + maximum % 2u;
    return minimum + roll % (maximum - minimum + 1u);
}

enum class RerollEffect : std::uint8_t {
    None = 0, Random, BossZone, MerchantZone, ShrineZone, ChestZone,
    EquipmentReward, SocketablesReward, UniqueReward, SetReward,
    JewelryReward, CharmsReward
};
// S14 Sounds.txt one-shots. Use convert_item, not the cursor-ready cue.
constexpr int PortalSound(RerollEffect effect) noexcept {
    switch (effect) {
    case RerollEffect::Random: return 11;             // cursor_convert_item
    case RerollEffect::BossZone: return 766;          // diablo_yell
    case RerollEffect::MerchantZone: return 221;      // item_gold
    case RerollEffect::ShrineZone: return 2608;       // object_shrine_holy
    case RerollEffect::ChestZone: return 2548;        // object_chest_special
    case RerollEffect::EquipmentReward: return 15;    // cursor_repair_item
    case RerollEffect::SocketablesReward: return 2669;// shrine_gemupgrade
    case RerollEffect::UniqueReward: return 240;      // item_rare
    case RerollEffect::SetReward: return 14;          // cursor_questdone
    case RerollEffect::JewelryReward: return 241;     // item_ring
    case RerollEffect::CharmsReward: return 214;      // item_charm
    default: return 0;
    }
}
constexpr RerollEffect RerollEffectForCode(const char* code) noexcept {
    if (!code || (code[3] != ' ' && code[3] != '\0'))
        return RerollEffect::None;
    if (code[0] == 'r' && code[1] == 'r' && code[2] == 'l')
        return RerollEffect::Random;
    if (code[0] == 'q' && code[1] == 'b' && code[2] == 's')
        return RerollEffect::BossZone;
    if (code[0] == 'q' && code[1] == 'm' && code[2] == 't')
        return RerollEffect::MerchantZone;
    if (code[0] == 'q' && code[1] == 's' && code[2] == 'h')
        return RerollEffect::ShrineZone;
    if (code[0] == 'q' && code[1] == 'c' && code[2] == 'h')
        return RerollEffect::ChestZone;
    if (code[0] == 'q' && code[1] == 'e' && code[2] == 'q')
        return RerollEffect::EquipmentReward;
    if (code[0] == 'q' && code[1] == 's' && code[2] == 'o')
        return RerollEffect::SocketablesReward;
    if (code[0] == 'q' && code[1] == 'u' && code[2] == 'n')
        return RerollEffect::UniqueReward;
    if (code[0] == 'q' && code[1] == 's' && code[2] == 'e')
        return RerollEffect::SetReward;
    if (code[0] == 'q' && code[1] == 'j' && code[2] == 'w')
        return RerollEffect::JewelryReward;
    if (code[0] == 'q' && code[1] == 'c' && code[2] == 'm')
        return RerollEffect::CharmsReward;
    return RerollEffect::None;
}

enum class RewardFocus : std::uint8_t {
    Equipment = 0, Socketables = 1, Unique = 2, Set = 3,
    Jewelry = 4, Charms = 5
};
constexpr unsigned FocusChanceBase(RewardFocus focus) noexcept {
    switch (focus) {
    case RewardFocus::Unique: return 1000;
    case RewardFocus::Set: return 1400;
    case RewardFocus::Jewelry: return 1000;
    case RewardFocus::Charms: return 800;
    default: return kBasisPoints;
    }
}
// Absolute percentage points, expressed in hundredths. Ten points of
// affix strength reach half the ceiling; repeated sources share one curve.
constexpr unsigned MapRewardBonusBP(RewardFocus focus, unsigned strength) noexcept {
    const unsigned ceiling = focus == RewardFocus::Equipment ? 500u :
        focus == RewardFocus::Socketables ? 300u : FocusChanceBase(focus) / 5;
    return static_cast<unsigned>(std::uint64_t(ceiling) * strength / (10ull + strength));
}
constexpr unsigned RewardFocusWeight(RewardFocus focus, unsigned depth) noexcept {
    if (focus == RewardFocus::Unique) return 5 + depth / 20;
    if (focus == RewardFocus::Set) return 7;
    return 12;
}
constexpr bool SparseFocus(RewardFocus focus) noexcept {
    return focus == RewardFocus::Unique || focus == RewardFocus::Set ||
           focus == RewardFocus::Jewelry || focus == RewardFocus::Charms;
}
// Share the whole zone's budget equally. Each band adds its marginal rate
// above the next band, so the multiplier changes smoothly with population.
// Zero is reserved for unscaled clear and boss payouts.
constexpr unsigned ZoneLootScaleBP(unsigned population) noexcept {
    if (!population) return 0;
    const auto capped = [population](unsigned limit) {
        return population < limit ? population : limit;
    };
    const unsigned premium = 2500 * capped(15) + 4000 * capped(25) +
        2500 * capped(40) + 1500 * capped(60);
    return 2000 + premium / population;
}
constexpr unsigned KillFocusBase(RewardFocus focus, unsigned depth) noexcept {
    if (focus == RewardFocus::Unique) {
        // A shallower opening ramp joins the original curve at depth 47.
        return depth < 47 ? 1790 + 9 * depth : 1178 + 22 * depth;
    }
    if (focus == RewardFocus::Set) return 2150;
    return focus == RewardFocus::Jewelry ? 850 : 700;
}
// One attempt per enemy (and one on clear), never one per planned gear slot.
constexpr unsigned FocusChance(RewardFocus focus, int magicFind,
    unsigned rewardBonusBP = 0, unsigned scaleBP = 0, int absoluteDepth = 1) noexcept {
    if (!SparseFocus(focus)) return kBasisPoints;
    const unsigned depth = absoluteDepth > 99 ? 99 : absoluteDepth < 1 ? 1 : absoluteDepth;
    const unsigned base = scaleBP ? KillFocusBase(focus, depth) * scaleBP / kBasisPoints :
        FocusChanceBase(focus);
    const bool named = focus == RewardFocus::Unique || focus == RewardFocus::Set;
    return DepthReward((named ? WithMagicFind(base, magicFind) : base) + rewardBonusBP,
        absoluteDepth, kBasisPoints);
}
constexpr RewardFocus RewardFocusForRoll(const RewardFocus* available,
    unsigned count, std::uint32_t roll, unsigned depth = 1) noexcept {
    if (!available || !count || count > 6) return RewardFocus::Equipment;
    unsigned totalWeight = 0;
    for (unsigned i = 0; i < count; ++i)
        totalWeight += RewardFocusWeight(available[i], depth);
    const unsigned sample = roll < kBasisPoints ? roll : kBasisPoints - 1;
    unsigned selected = static_cast<unsigned>(
        std::uint64_t(sample) * totalWeight / kBasisPoints);
    for (unsigned i = 0; i < count; ++i) {
        const unsigned weight = RewardFocusWeight(available[i], depth);
        if (selected < weight) return available[i];
        selected -= weight;
    }
    return RewardFocus::Equipment;
}


constexpr bool TypeAllowsQuality(int quality, bool alwaysNormal,
    bool alwaysMagic, bool canRare) noexcept {
    switch (quality) {
    case 2: return !alwaysMagic;
    case 4: return !alwaysNormal;
    case 6: return canRare;
    default: return true;
    }
}
constexpr int RewardQualityAttempt(int requested, unsigned attempt,
    bool whiteOnly, bool starter = false) noexcept {
    if (requested != 2 && requested != 4 && requested != 6) return -1;
    if (starter) return attempt == 0 && requested == 4 ? 4 : -1;
    if (whiteOnly)
        return attempt == 0 && requested == 2 ? 2 : -1;
    if (attempt == 0) return requested;
    if (requested == 2) return attempt == 1 ? 4 : -1;
    if (requested == 4) return attempt == 1 ? 2 : -1;
    return attempt == 1 ? 4 : attempt == 2 ? 2 : -1;
}
enum class BaseKind : std::uint8_t { Equipment, Jewelry, Charm, Jewel };

constexpr int AccessoryQuality(BaseKind kind, int level, unsigned roll, int magicFind,
    int absoluteDepth = 0) noexcept {
    const unsigned progress = level <= 1 ? 0 : level >= 60 ? 59 : unsigned(level - 1);
    const auto namedChance = [&](unsigned base) {
        return DepthReward(WithMagicFind(base, magicFind), absoluteDepth, kBasisPoints);
    };
    if (kind == BaseKind::Jewelry) {
        const unsigned unique = namedChance(15 * (progress < 40 ? progress : 40));
        if (roll < unique) return 7;
        const unsigned named = unique + namedChance(150 * progress / 59);
        if (roll < named) return 5;
        return roll < named + WithMagicFind(4500 + 1000 * progress / 59, magicFind) ? 6 : 4;
    }
    if (kind == BaseKind::Charm)
        return roll < namedChance(300 * progress / 59) ? 7 : 4;
    const unsigned unique = namedChance(100 * progress / 59);
    if (roll < unique) return 7;
    return roll < unique + WithMagicFind(500 + 3000 * progress / 59, magicFind) ? 6 : 4;
}

constexpr bool RewardSpecialBaseCode(const char* code,
    BaseKind kind, int charmSize) noexcept {
    if (!code || (code[3] != '\0' && code[3] != ' ')) return false;
    switch (kind) {
    case BaseKind::Jewelry:
        return (code[0] == 'r' && code[1] == 'i' && code[2] == 'n') ||
            (code[0] == 'a' && code[1] == 'm' && code[2] == 'u');
    case BaseKind::Charm:
        return code[0] == 'c' && code[1] == 'm' &&
            code[2] >= '1' && code[2] <= '3' &&
            (!charmSize || code[2] == '0' + charmSize);
    case BaseKind::Jewel:
        return code[0] == 'j' && code[1] == 'e' && code[2] == 'w';
    case BaseKind::Equipment:
        return false;
    }
    return false;
}
enum class DropKind : std::uint8_t {
    None, Equipment, SocketedEquipment, Unique, Set,
    Socketable, Jewelry, Charms
};

constexpr bool IsFocusedGearDrop(DropKind kind) noexcept {
    return kind == DropKind::Equipment || kind == DropKind::SocketedEquipment ||
        kind == DropKind::Socketable;
}

constexpr unsigned GearChance(DropKind kind, unsigned scaleBP, int absoluteDepth = 0) noexcept {
    // Multi-slot groups get a quarter of the bonus to limit ground clutter.
    const unsigned base = kind == DropKind::Socketable ? 2750 : 2200;
    const unsigned chance = scaleBP ? base * scaleBP / kBasisPoints : 2500;
    return chance + (DepthReward(chance, absoluteDepth, 3 * kBasisPoints) - chance) / 4;
}
constexpr bool KeepFocusedGearRoll(std::uint32_t roll, DropKind kind, unsigned scaleBP,
    int absoluteDepth = 0) noexcept {
    return roll % kBasisPoints < GearChance(kind, scaleBP, absoluteDepth);
}

struct DropGroup {
    DropKind kind;
    std::uint8_t count;
};

struct MonsterDropPlan {
    DropGroup primary;
    DropGroup secondary;
};

constexpr unsigned FourItemChanceAtDepth(int depth) noexcept {
    const unsigned boundedDepth = depth < 1 ? 1u :
        depth > 99 ? 99u : static_cast<unsigned>(depth);
    return 2500u + 2500u * (boundedDepth - 1u) / 98u;
}

constexpr unsigned MonsterDropCountAtDepth(int depth,
    std::uint32_t roll) noexcept {
    const unsigned sample = roll < kBasisPoints ?
        roll : kBasisPoints - 1;
    const unsigned fourChance = FourItemChanceAtDepth(depth);
    const unsigned otherChance = kBasisPoints - fourChance;
    if (sample >= otherChance) return 4;
    return 1u + static_cast<unsigned>(
        std::uint64_t(sample) * 3u / otherChance);
}

constexpr MonsterDropPlan PlanMonsterDrops(RewardFocus focus,
    std::uint8_t primaryCount) noexcept {
    if (!primaryCount || primaryCount > 4)
        return {{DropKind::None, 0}, {DropKind::None, 0}};
    constexpr std::uint8_t three = 3;
    switch (focus) {
    case RewardFocus::Equipment:
        return {{DropKind::Equipment, primaryCount}, {DropKind::None, 0}};
    case RewardFocus::Socketables:
        return {{DropKind::SocketedEquipment, primaryCount},
            {DropKind::Socketable, three}};
    case RewardFocus::Unique:
        return {{DropKind::Unique, 1}, {DropKind::None, 0}};
    case RewardFocus::Set:
        return {{DropKind::Set, 1}, {DropKind::None, 0}};
    case RewardFocus::Jewelry:
        return {{DropKind::Jewelry, 1}, {DropKind::None, 0}};
    case RewardFocus::Charms:
        return {{DropKind::Charms, 1}, {DropKind::None, 0}};
    }
    return {{DropKind::None, 0}, {DropKind::None, 0}};
}
} // namespace RoguelikeLoot
