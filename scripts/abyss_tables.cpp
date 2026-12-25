// Compiled against the trusted release's corresponding source, not the checkout.
#include "RoguelikeProgression.h"
#include "RoguelikeMonsterScaling.h"
#include "RoguelikeLoot.h"
#include "RoguelikeBosses.h"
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
    case OfferKind::Imbue: return "Hellforge";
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
    table("Beyond depth 99", "Life and damage relative to depth 99. Odds before Magic Find and portal modifiers. Other loot tables show base values through 99 unless noted.",
        {"Depth", "Life ×", "Damage ×", "Rare gear %", "Unique clear %", "Boss unique %", "Boss Transmutation Edict %", "Chest unique %"}, [](auto row) {
        using namespace RoguelikeMonsterScaling;
        for (int d : {99, 100, 120, 149, 199, 299, 500}) {
            row(d, (10000. + LifeBonusBP(d)) / (10000 + LifeBonusBP(99)),
                ScaleHit(10000, d) / 10000.,
                percent([=](auto r) { return EquipmentDropQuality(d, r) == 6; }),
                FocusChance(RewardFocus::Unique, 0, 0, 0, d) / 100.,
                DepthReward(BossUniqueChance(0), d, kBasisPoints) / 100.,
                percent([=](auto r) { return BossDropsTalisman(r, d); }),
                percent([=](auto r) { return ChestRewardForRoll(r, d) == ChestReward::Unique; }));
        }
    });
    std::cout << ',';
    table("Ordinary equipment quality", "Per Equipment roll at zero Magic Find. No sets, uniques or runes. Rare maps add 50 effective Magic Find to this roll. Magic Find increases rare odds by up to half, at the expense of magic.",
        {"Run depth", "Normal %", "Magic %", "Rare %"}, [](auto row) {
        for (int d = 1; d <= 99; ++d) {
            auto chance = [d](int q) { return percent([=](auto r) { return EquipmentDropQuality(d, r) == q; }); };
            row(d, chance(2), chance(4), chance(6));
        }
    });
    std::cout << ',';
    table("Monster loot plan", "Equipment and Socketables only. Planned slots before gear retention, not guaranteed items. Socketables also rolls a gem, a rune and a jewel. The minor mana potion rolls separately.",
        {"Run depth", "Mana potion %", "1 slot %", "2 slots %", "3 slots %", "4 slots %"}, [](auto row) {
        for (int d = 1; d <= 99; ++d) {
            auto slots = [d](unsigned n) { return percent([=](auto r) { return MonsterDropCountAtDepth(d, r) == n; }); };
            row(d, percent([=](auto r) { return DropsEarlyManaPotion(d, r); }), slots(1), slots(2), slots(3), slots(4));
        }
    });
    std::cout << ',';
    table("Sanctuary", "Chance per potion. The chest contains four to ten rejuvenations.",
        {"Character level", "Full rejuvenation %"}, [](auto row) {
        for (int level = 1; level <= 99; ++level)
            row(level, percent([=](auto r) { return SanctuaryFullRejuvenation(level, r); }, 64));
    });
    std::cout << ',';
    table("Zone returns", "Every ordinary monster in a zone uses the same multiplier, fixed at initialization. Examples use depth 1 before Magic Find and portal bonuses. Clears and designated bosses are unaffected.",
        {"Initial monsters", "Multiplier %", "Gear slot %", "Material slot %", "Unique %", "Set %", "Jewelry %", "Charm %"}, [](auto row) {
        for (unsigned population : {5u, 15u, 20u, 25u, 30u, 40u, 50u, 60u, 80u, 100u}) {
            const unsigned scale = ZoneLootScaleBP(population);
            row(population, scale / 100., GearChance(DropKind::Equipment, scale) / 100.,
                GearChance(DropKind::Socketable, scale) / 100.,
                FocusChance(RewardFocus::Unique, 0, 0, scale) / 100.,
                FocusChance(RewardFocus::Set, 0, 0, scale) / 100.,
                FocusChance(RewardFocus::Jewelry, 0, 0, scale) / 100.,
                FocusChance(RewardFocus::Charms, 0, 0, scale) / 100.);
        }
    });
    std::cout << ',';
    table("Combat retention", "Clears and bosses use the slot gate below. For ordinary kills use Zone returns instead of the clear slot gate. Gear and materials must also pass the item gate.",
        {"Gate", "Ordinary monster %", "Designated boss %"}, [](auto row) {
        auto gear = GearChance(DropKind::Equipment, 0) / 100.;
        row(std::quoted("Clear or boss slot"), gear, gear);
        auto keep = [](bool boss) { return percent([=](auto r) { return KeepCombatDrop(boss, r); }); };
        row(std::quoted("Ordinary item"), keep(false), keep(true));
    });
    std::cout << ',';
    table("Exclusive uniques", "One bonus roll on encounter completion, in addition to the trophy and corrupted rewards. Each item in the winning pool is equally likely.",
        {"Encounter", "Pool size", "One in"}, [](auto row) {
            row(std::quoted("Diablo Clone"), RoguelikeBosses::kCloneExclusives.size(), RoguelikeBosses::kExclusiveOneIn);
            row(std::quoted("Rathma and Mendeln"), RoguelikeBosses::kRathmaExclusives.size(), RoguelikeBosses::kExclusiveOneIn);
        });
    std::cout << ',';
    table("Rare materials", "Bonus rolls are independent of Magic Find. Treasure rolls once per room, on its first chest. Treasure Fallen rolls on each carrier kill, never at half health.",
        {"Item", "Source", "One in"}, [](auto row) {
            row(std::quoted("Lilith's Mirror"), std::quoted("Treasure Fallen"), kMirrorOneIn);
            row(std::quoted("Lilith's Mirror"), std::quoted("Boss at depth " + std::to_string(kMirrorBossDepth) + "+"), kMirrorOneIn);
            row(std::quoted("Vial of Lightsong"), std::quoted("Treasure or Boss"), kVialOneIn);
        });
    std::cout << ',';
    table("Corrupted boss rewards", "Each designated boss in a Boss zone drops this many corrupted items in addition to any trophy. Each item rolls independently for a unique and falls back to a rare if no unique is eligible.",
        {"Items", "Chance %"}, [](auto row) {
        for (unsigned count = 1; count <= kBossMaximumRewards; ++count)
            row(count, 100.0 / kBossMaximumRewards);
    });
    std::cout << ',';
    table("Portal bonuses", "Dangerous modifiers and Fortune share diminishing returns. The displayed percentage points apply after Magic Find. Equipment upgrades magic rolls to rare. Socketables rolls once per ordinary kill, not on clear. Other bonuses apply per ordinary kill and on clear.",
        {"Reward", "5 strength", "10 strength", "20 strength"}, [](auto row) {
            const auto bonus = [&](const char* name, RewardFocus focus) {
                row(std::quoted(name), MapRewardBonusBP(focus, 5) / 100.,
                    MapRewardBonusBP(focus, 10) / 100., MapRewardBonusBP(focus, 20) / 100.);
            };
            bonus("Rare equipment", RewardFocus::Equipment);
            bonus("Extra rune", RewardFocus::Socketables);
            bonus("Unique", RewardFocus::Unique);
            bonus("Set", RewardFocus::Set);
            bonus("Jewelry", RewardFocus::Jewelry);
            bonus("Charm", RewardFocus::Charms);
        });
    std::cout << ',';
    table("Magic Find", "Clear chances before portal bonuses. Ordinary kills use the same relative Magic Find increase on their reduced or boosted Unique and Set chances. Jewelry and Charms benefit via quality rather than quantity. Boss unique chance is per corrupted item, subject to eligibility.",
        {"Magic Find", "Unique %", "Set %", "Jewelry %", "Charms %", "Boss unique %"}, [](auto row) {
        for (int mf : {0, 50, 100, 200, 400, 800, 1600})
            row(mf, FocusChance(RewardFocus::Unique, mf) / 100., FocusChance(RewardFocus::Set, mf) / 100.,
                FocusChance(RewardFocus::Jewelry, mf) / 100., FocusChance(RewardFocus::Charms, mf) / 100.,
                BossUniqueChance(mf) / 100.);
    });
    std::cout << ',';
    table("Worldstone Shards", "The first chest pays once per Treasure room. Depth scaling can raise its stack to three. The main Boss drop is independent of corrupted rewards and rerolls.",
        {"Source", "Chance %", "Minimum on hit", "Maximum on hit"}, [](auto row) {
        row(std::quoted("Treasure room"), 100, 1, 2);
        row(std::quoted("Main boss"), 100, kBossShardMinimum, kBossShardMaximum);
    });
    std::cout << ',';
    table("Treasure chest slots", "One to three regular slots per chest. An unavailable named request retries as rare. The first chest opened pays the room’s Worldstone Shards.",
        {"Maximum slots", "Unique %", "Set %", "Rare %", "Magic %"}, [](auto row) {
        auto chance = [](ChestReward kind) { return percent([=](auto r) { return ChestRewardForRoll(r) == kind; }); };
        row(kChestMaximumRewards, chance(ChestReward::Unique), chance(ChestReward::Set),
            chance(ChestReward::Rare), chance(ChestReward::Magic));
    });
    std::cout << ',';
    table("Bonus scrolls", "One additional roll per opened Treasure chest, or per designated boss kill in a Boss zone. The chest chooses uniformly among ten Edicts when that branch wins.",
        {"Source", "Transmutation Edict %", "Targeted Edict %", "No scroll %"}, [](auto row) {
        auto chest = [](ChestReroll kind) { return percent([=](auto r) { return ChestRerollForRoll(r) == kind; }); };
        row(std::quoted("Treasure chest"), chest(ChestReroll::Talisman), chest(ChestReroll::Edict), chest(ChestReroll::None));
        auto boss = percent([](auto r) { return BossDropsTalisman(r); });
        row(std::quoted("Designated boss"), boss, 0, 100 - boss);
    });
    std::cout << ',';
    table("Treasure chest gold", "Pile count is uniform from one to the listed maximum. Each pile rolls an inclusive amount within the range.",
        {"Run depth", "Max piles", "Min gold per pile", "Max gold per pile"}, [](auto row) {
        for (int d = 1; d <= 99; ++d) {
            const int minimum = ChestGoldRollMinimum(d);
            row(d, kChestMaximumGoldPiles, DroppedGold(minimum), DroppedGold(minimum + minimum / 2));
        }
    });
    std::cout << ',';
    table("Rune tiers", "Share of rune rolls with all 33 ranks unlocked. Lower levels renormalize eligible weights. Starter rolls reach Thul by item level 17. Socketables and Treasure Fallen unlock up to one extra rank. After 65 the ceiling advances twice as fast through Jah, not Cham or Zod.",
        {"Rune ranks", "Ordinary %", "Socketables and Fallen %"}, [](auto row) {
        unsigned first = 0;
        for (auto [last, name] : std::initializer_list<std::pair<unsigned, const char*>>{
                {10,"El–Thul"}, {15,"Amn–Hel"}, {20,"Io–Lem"}, {23,"Pul–Mal"}, {25,"Ist–Gul"},
                {27,"Vex–Ohm"}, {29,"Lo–Sur"}, {31,"Ber–Jah"}, {33,"Cham–Zod"}}) {
            unsigned normal = 0, specialist = 0;
            for (; first < last; ++first) {
                normal += kRuneTickets[first];
                specialist += kSpecialistRuneTickets[first];
            }
            row(std::quoted(name), normal / 600., specialist / 600.);
        }
    });
    std::cout << ',';
    table("Jewelry and charm quality", "Zero Magic Find, before eligibility checks. Only grand charms can retain a unique roll. Ineligible named rolls fall back to rare jewelry or magic charms.",
        {"Item level", "Rare jewelry %", "Set jewelry %", "Unique jewelry %", "Unique grand charm %"}, [](auto row) {
        for (int level = 1; level <= 99; ++level) {
            auto chance = [level](BaseKind kind, int quality) {
                return percent([=](auto r) { return AccessoryQuality(kind, level, r, 0) == quality; });
            };
            row(level, chance(BaseKind::Jewelry, 6), chance(BaseKind::Jewelry, 5),
                chance(BaseKind::Jewelry, 7), chance(BaseKind::Charm, 7));
        }
    });
    std::cout << ',';
    table("Socketables gem grade", "Per Socketables-focus gem selection, not per kill or per socketable. Only eligible gem bases of the selected grade can drop; a missing grade is not replaced by a nearby one.",
        {"Run depth", "Regular %", "Flawless %", "Perfect %"}, [](auto row) {
        for (int d = 1; d <= 99; ++d) {
            auto grade = [d](unsigned g) { return percent([=](auto r) { return SocketablesGemTier(d, r) == g; }); };
            row(d, grade(2), grade(3), grade(4));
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
                      << ",\"baseHp\":" << baseHp << ",\"scaledHp\":"
                      << double(BoostRaw(hp.maximumRaw, LifeBonusBP(zone))) / kHitPointUnit << '}';
            first = false;
        }
    }
    std::cout << "],\"firstForgeDepth\":" << firstForgeDepth
              << ",\"forgePercent\":" << 100.0 / forgeChanceDenominator << ",\"lootTables\":[";
    lootTables();
    std::cout << "]}\n";
}
