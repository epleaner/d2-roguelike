// Compiled against the trusted release's corresponding source, not the checkout.
#include "RoguelikeProgression.h"
#include "RoguelikeMonsterScaling.h"
#include "RoguelikeLoot.h"
#include "MerchantQuality.h"
#include <iomanip>
#include <iostream>
#include <map>
#include <stdexcept>

using namespace RoguelikeProgression;

const char* label(OfferKind kind) {
    switch (kind) {
    case OfferKind::Monster: return "Monster";
    case OfferKind::Boss: return "Boss";
    case OfferKind::Market: return "Market";
    case OfferKind::Sanctuary: return "Sanctuary";
    case OfferKind::Chest: return "Treasure";
    case OfferKind::Armory: return "Armory";
    case OfferKind::EvilUrns: return "Evil Urns";
    case OfferKind::Imbue: return "Imbue";
    case OfferKind::Malus: return "Horadric Malus";
    case OfferKind::TreasureFallen: return "Treasure Fallen";
    case OfferKind::Forge: break; // Not an ordinary slot roll.
    }
    throw std::logic_error("Unmapped ordinary offer");
}

void offers(unsigned depth, bool market) {
    std::map<OfferKind, unsigned> counts;
    for (unsigned roll = 0; roll < offerBasisPoints; ++roll)
        ++counts[ChooseOfferKind(depth, roll, market)];
    std::cout << "{\"depth\":" << depth << ",\"marketAllowed\":" << market << ",\"rates\":{";
    bool first = true;
    for (auto [kind, count] : counts) {
        std::cout << (first ? "" : ",") << '"' << label(kind) << "\":" << 100.0 * count / offerBasisPoints;
        first = false;
    }
    std::cout << "}}";
}

// Percentages describe the native decision's roll buckets, not observed
// frequencies over seeds or compounded probabilities of generating an item.
template<class Predicate>
double percent(Predicate accepts, unsigned domain = RoguelikeLoot::kBasisPoints) {
    unsigned count = 0;
    for (unsigned roll = 0; roll < domain; ++roll) count += accepts(roll);
    return 100.0 * count / domain;
}

template<class Rows>
void table(const char* title, const char* description,
           std::initializer_list<const char*> columns, Rows emitRows) {
    std::cout << "{\"title\":" << std::quoted(title) << ",\"description\":" << std::quoted(description)
              << ",\"columns\":[";
    bool first = true;
    for (auto column : columns) {
        std::cout << (first ? "" : ",") << std::quoted(column);
        first = false;
    }
    std::cout << "],\"rows\":[";
    first = true;
    emitRows([&](auto firstCell, auto... cells) {
        std::cout << (first ? "[" : ",[") << firstCell;
        ((std::cout << ',' << cells), ...);
        std::cout << ']';
        first = false;
    });
    std::cout << "]}";
}

void lootTables() {
    using namespace RoguelikeLoot;
    table("Ordinary equipment quality", "Per non-named Equipment-focus quality roll, not per kill. The starter zone requests magic instead. Magic and rare zone affixes raise the minimum; eligible bases and quality retries affect the item produced.",
        {"Run depth", "Normal %", "Magic %", "Rare %"}, [](auto row) {
        for (int d = 1; d <= 99; ++d) {
            auto chance = [d](int q) { return percent([=](auto r) { return EquipmentDropQuality(d, r) == q; }); };
            row(d, chance(2), chance(4), chance(6));
        }
    });
    std::cout << ',';
    table("Monster loot plan", "Per kill entering ordinary combat loot. The minor mana potion has a separate roll. Counts are planned primary slots before retention or eligibility, not items on the ground; Socketables also plans secondary slots.",
        {"Run depth", "Mana potion %", "1 slot %", "2 slots %", "3 slots %", "4 slots %"}, [](auto row) {
        for (int d = 1; d <= 99; ++d) {
            auto slots = [d](unsigned n) { return percent([=](auto r) { return MonsterDropCountAtDepth(d, r) == n; }); };
            row(d, percent([=](auto r) { return DropsEarlyManaPotion(d, r); }), slots(1), slots(2), slots(3), slots(4));
        }
    });
    std::cout << ',';
    table("Character-level rolls", "Equipment focus: set and unique requests precede ordinary quality outside the starter zone; unavailable named gear can fall back to rare. The bonus rune rolls once after the loot groups and still needs an eligible base and combat retention. Full rejuvenation is per Sanctuary potion, not per kill.",
        {"Character level", "Set request %", "Unique request %", "Bonus rune gate %", "Full rejuvenation %"}, [](auto row) {
        for (int level = 1; level <= 99; ++level) {
            auto named = [level](int q) { return percent([=](auto r) {
                return MerchantQuality::ToItemQuality(MerchantQuality::Select(level, r), 2) == q;
            }); };
            row(level, named(5), named(7), percent([=](auto r) { return DropsRune(level, r); }),
                percent([=](auto r) { return SanctuaryFullRejuvenation(level, r); }, 39));
        }
    });
    std::cout << ',';
    table("Combat retention", "Separate conditional gates, not overall drop rates. Focused equipment, socketed equipment and socketable slots must pass the gear gate before ordinary retention. Dedicated unique/set and focused jewelry/charm slots use their own retention instead.",
        {"Gate", "Ordinary monster %", "Designated boss %"}, [](auto row) {
        auto gear = percent(KeepFocusedGearRoll, 4);
        row(std::quoted("Focused gear slot"), gear, gear);
        for (bool dedicated : {false, true}) {
            auto keep = [=](bool boss) { return percent([=](auto r) { return KeepCombatDrop(boss, r, dedicated); }); };
            row(std::quoted(dedicated ? "Dedicated unique/set" : "Ordinary item"), keep(false), keep(true));
        }
        auto accessory = [](bool boss) { return percent([=](auto r) { return KeepFocusedAccessoryDrop(boss, r); }, kAccessoryDropRolls); };
        row(std::quoted("Focused jewelry/charm"), accessory(false), accessory(true));
    });
    std::cout << ',';
    table("Treasure chest slots", "Requested tier per regular Treasure slot. A unique or set request without an eligible named base retries as rare; prior unique IDs in the zone are excluded. Shards, gold and the bonus scroll are separate.",
        {"Slots per chest", "Unique %", "Set %", "Rare %", "Rune %"}, [](auto row) {
        auto chance = [](ChestReward kind) { return percent([=](auto r) { return ChestRewardForRoll(r) == kind; }); };
        row(kChestRewardCount, chance(ChestReward::Unique), chance(ChestReward::Set), chance(ChestReward::Rare), chance(ChestReward::Rune));
    });
    std::cout << ',';
    table("Bonus scrolls", "One additional roll per opened Treasure chest, or per designated boss kill in a Boss zone. The chest chooses uniformly among ten Edicts when that branch wins.",
        {"Source", "Talisman %", "Any Edict %", "No scroll %"}, [](auto row) {
        auto chest = [](ChestReroll kind) { return percent([=](auto r) { return ChestRerollForRoll(r) == kind; }); };
        row(std::quoted("Treasure chest"), chest(ChestReroll::Talisman), chest(ChestReroll::Edict), chest(ChestReroll::None));
        auto boss = percent(BossDropsTalisman);
        row(std::quoted("Designated boss"), boss, 0, 100 - boss);
    });
    std::cout << ',';
    table("Treasure chest gold", "Pile count is uniform from one to the listed maximum. Each pile rolls an inclusive amount within the range. The chest also attempts a separate stack of one to four Worldstone Shards.",
        {"Run depth", "Max piles", "Min gold per pile", "Max gold per pile"}, [](auto row) {
        for (int d = 1; d <= 99; ++d) {
            int minimum = ChestGoldMinimum(d);
            row(d, kChestMaximumGoldPiles, minimum, minimum + minimum / 2);
        }
    });
    std::cout << ',';
    table("Socketables gem grade", "Per Socketables-focus gem selection, not per kill or per socketable. Only eligible gem bases of the selected grade can drop; a missing grade is not replaced by a nearby one.",
        {"Run depth", "Chipped %", "Flawed %", "Normal %", "Flawless %", "Perfect %"}, [](auto row) {
        for (int d = 1; d <= 99; ++d) {
            auto grade = [d](unsigned g) { return percent([=](auto r) { return SocketablesGemTier(d, r) == g; }); };
            row(d, grade(0), grade(1), grade(2), grade(3), grade(4));
        }
    });
}

int main() {
    std::cout << std::boolalpha << std::setprecision(15) << "{\"offers\":[";
    for (unsigned depth = 1; depth <= 30; ++depth) {
        if (depth != 1) std::cout << ',';
        offers(depth, true);
        std::cout << ',';
        offers(depth, false);
    }
    for (unsigned depth : {50, 80, 85, 99})
        for (bool market : {true, false}) {
            std::cout << ',';
            offers(depth, market);
        }
    std::cout << "],\"hp\":[";
    using namespace RoguelikeMonsterScaling;
    bool first = true;
    for (int native : {1, 10, 50, 85}) {
        for (int zone : {1, 10, 50, 85, 99}) {
            constexpr int baseHp = 100;
            HitPoints hp{};
            if (!ScaleHitPoints(native, zone, baseHp * kHitPointUnit, baseHp * kHitPointUnit, hp)) return 1;
            std::cout << (first ? "" : ",") << "{\"nativeLevel\":" << native << ",\"zoneLevel\":" << zone
                      << ",\"baseHp\":" << baseHp << ",\"scaledHp\":" << double(hp.maximumRaw) / kHitPointUnit << '}';
            first = false;
        }
    }
    std::cout << "],\"forgePercent\":" << 100.0 / forgeChanceDenominator << ",\"lootTables\":[";
    lootTables();
    std::cout << "]}\n";
}
