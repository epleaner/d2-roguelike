// Compiled against the trusted release's corresponding source, not the checkout.
#include "RoguelikeProgression.h"
#include "RoguelikeMonsterScaling.h"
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
    std::cout << "],\"forgePercent\":" << 100.0 / forgeChanceDenominator << "}\n";
}
