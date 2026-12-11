// Server-thread state only. Native monsters are not restored from a run snapshot.
// A spent urn is persistent; its six live identities belong only to this game.
struct UrnChampion {
    UnitAny* unit = nullptr;
    DWORD id = 0;
    bool claimed = false;
};
struct UrnChampionPack {
    int level = 0;
    std::array<UrnChampion, 6> members{};
};
std::array<UrnChampionPack, 5> urnChampionPacks{};

UrnChampion* FindUrnChampion(int level, const UnitAny* unit) {
    for (auto& pack : urnChampionPacks) {
        if (pack.level != level) continue;
        for (auto& member : pack.members)
            if (member.unit == unit && member.id == unit->dwUnitId) return &member;
    }
    return nullptr;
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
    // Never replay an uncertain operation or block the portals. Confirmed members
    // of a partial pack retain their individual payouts.
    return result.value("status", "") == "partial";
}

void AwardUrnChampionInfusion(void* game, UnitAny* player, UnitAny* defender, int level) {
    UrnChampion* member = FindUrnChampion(level, defender);
    if (!member || member->claimed) return;
    member->claimed = true; // Claim before re-entering the game item constructor.
    using Category = MerchantQuality::Category;
    static constexpr std::array<Category, 7> infusions{{Category::CraftBlood, Category::CraftCaster,
        Category::CraftHitpower, Category::CraftSafety, Category::CraftVampiric,
        Category::CraftBountiful, Category::CraftPrismatic}};
    static thread_local std::minstd_rand random(GetTickCount() ^ defender->dwUnitId);
    const auto category = infusions[std::uniform_int_distribution<size_t>(0, infusions.size() - 1)(random)];
    const auto code = MerchantQuality::CraftInfusionCode(category);
    const auto& zone = zoneSlots[level];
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
    }
}
