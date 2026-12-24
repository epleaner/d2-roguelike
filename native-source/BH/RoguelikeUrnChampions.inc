// Server-thread state only. Native monsters are not restored from a run snapshot.
// A spent urn is persistent; its six live identities belong only to this game.
struct UrnChampion {
    UnitAny* unit = nullptr;
    DWORD id = 0;
    bool slain = false;
};
struct UrnChampionPack {
    int level = 0;
    std::array<UrnChampion, 6> members{};
    unsigned infusionBit = 0;

    UrnChampion* Find(int area, const UnitAny* unit) {
        if (area == level)
            for (auto& member : members)
                if (member.unit == unit && member.id == unit->dwUnitId) return &member;
        return nullptr;
    }
};
std::array<UrnChampionPack, 5> urnChampionPacks{};

// Native treasure rolls may precede or follow the pack's death callback.
bool UrnPackMember(int level, const UnitAny* unit) {
    for (auto& pack : urnChampionPacks)
        if (pack.Find(level, unit)) return true;
    return false;
}

UrnChampionPack* ClaimClearedUrnPack(int level, const UnitAny* defender) {
    for (auto& pack : urnChampionPacks) {
        auto* member = pack.Find(level, defender);
        if (!member) continue;
        const auto& members = pack.members;
        if (member->slain) return nullptr;
        member->slain = true; // Commit before the drop constructor can re-enter.
        return std::all_of(members.begin(), members.end(),
            [](const UrnChampion& m) { return m.slain; }) ? &pack : nullptr;
    }
    return nullptr;
}

// Keep one infusion per clear, but favor recipes not yet won in this room.
// Five urns cannot exhaust the seven recipes.
unsigned UrnInfusionIndex(int level, int absoluteDepth, unsigned recipes, std::minstd_rand& random) {
    unsigned seen = 0;
    for (const auto& pack : urnChampionPacks)
        if (pack.level == level) seen |= pack.infusionBit;
    const unsigned avoid = RoguelikeLoot::DepthReward(5000, absoluteDepth, 15000) - 5000;
    if (!seen || !avoid || random() % 10000 >= avoid)
        return std::uniform_int_distribution<unsigned>(0, recipes - 1)(random);
    unsigned choice = 0, eligible = 0;
    for (unsigned i = 0; i < recipes; ++i)
        if (!(seen & (1u << i)) && std::uniform_int_distribution<unsigned>(1, ++eligible)(random) == 1)
            choice = i;
    return choice;
}

bool SpawnEvilUrnPack(void* game, UnitAny* player, UnitAny* urn, int level, unsigned index) {
    // The object operator authenticated game, epoch, stage, reach and source urn.
    // Execute reserves the entire pack before the first S14 constructor call.
    auto& zone = zoneSlots[level];
    if (index >= zone.urnIds.size() || zone.kind != Pending::ZoneKind::EvilUrns ||
        zone.urnIds[index] != urn->dwUnitId) return false;
    ServerMonsters::Request::UrnPackSpawn spawn{urn};
    ServerMonsters::Request request;
    request.urnPack = &spawn;
    request.encounterLevel = zone.configuredRow.wMonLvl[0];
    using Rank = ServerMonsters::Rank;
    static thread_local std::minstd_rand packRandom(GetTickCount() ^ urn->dwUnitId);
    const int count = static_cast<int>(spawn.members.size());
    if (std::bernoulli_distribution(0.5)(packRandom)) {
        request.enemies.push_back({zone.selectedClassId, -1, Rank::Unique, 1});
        request.enemies.push_back({zone.selectedClassId, -1, Rank::Normal, count - 1});
    } else {
        request.enemies.push_back({zone.selectedClassId, -1, Rank::Champion, count});
    }
    const json result = ServerMonsters::Execute(game, player, request);
    auto& pack = urnChampionPacks[index];
    pack = {};
    pack.level = level;
    for (size_t i = 0; i < spawn.members.size(); ++i) {
        // Track only monsters returned by this urn's own constructors.
        if (UnitAny* unit = spawn.members[i]) pack.members[i] = {unit, unit->dwUnitId};
    }
    if (result.value("ok", false)) return true;
    runEncounterWarning = result.value("error", "Evil Urn pack construction failed");
    // A native constructor may already have run even if it returned no pointer.
    // Never replay an uncertain operation or block the portals. An absent
    // member cannot be slain, so an incomplete pack cannot pay out.
    return result.value("status", "") == "partial";
}

void AwardUrnChampionInfusion(void* game, UnitAny* player, UnitAny* defender, int level) {
    auto* pack = ClaimClearedUrnPack(level, defender);
    if (!pack) return;
    using Category = MerchantQuality::Category;
    static constexpr std::array<Category, 7> infusions{{Category::CraftBlood, Category::CraftCaster,
        Category::CraftHitpower, Category::CraftSafety, Category::CraftVampiric,
        Category::CraftBountiful, Category::CraftPrismatic}};
    static thread_local std::minstd_rand random(GetTickCount() ^ defender->dwUnitId);
    auto& zone = zoneSlots[level];
    const bool cleared = RoguelikeUberSources::ClaimLast(zone.urnClearedMask,
        static_cast<unsigned>(pack - urnChampionPacks.data()), urnChampionPacks.size());
    const unsigned index = UrnInfusionIndex(level, zone.absoluteDepth, infusions.size(), random);
    const auto code = MerchantQuality::CraftInfusionCode(infusions[index]);
    const int itemLevel = RoguelikeLoot::RewardItemLevel(zone.configuredRow.wMonLvl[0],
        zone.depth, zone.testOnly);
    const json drop = DropRunMisc(game, player, defender, itemLevel, static_cast<DWORD>(random()),
        reinterpret_cast<const char*>(&code));
    if (!drop.value("ok", false)) {
        // The claim is final even when native cleanup is uncertain. Nothing
        // else depends on this optional fight, and its exits must stay usable.
        ++runDropFailureCount;
        runDropError = drop.value("error", "Evil Urn infusion placement failed");
        if (drop.value("cleanup_uncertain", false)) runDropError += "; cleanup uncertain";
    } else pack->infusionBit = 1u << index;
    if (cleared) RollUberSource(game, player, defender, zone, RoguelikeUberSources::Urns);
}
