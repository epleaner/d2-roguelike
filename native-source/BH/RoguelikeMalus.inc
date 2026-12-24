// S14 Patch #2: Objects 108 (HM), SuperUniques 20 / MonStats 402 (The Smith).
constexpr int kMalusOperate = 21;
constexpr int kSmithClass = 402, kSmithSuperUnique = 20;
ContainerOperate stockMalusOperate = nullptr;

// D2Game +2F43A calls InitFn with this record in ECX. Stock InitFn 15 writes
// the Act I quest's stand GUID and mode even when the object is outside Act I.
struct MalusInit { void* game; UnitAny* object; Room1* room; void* region; ObjectTxt* row; int x, y; };
using MalusInitFn = void (__fastcall*)(MalusInit*);
MalusInitFn stockMalusInit = nullptr;
struct MalusConstruction;
thread_local MalusConstruction* constructingMalus = nullptr;
struct MalusConstruction {
    void* game; Room1* room; RunTile tile; UnitAny* stand = nullptr;
    MalusConstruction(void* g, const RunLayout& layout)
        : game(g), room(layout.actorRooms[0]), tile(layout.actors[0]) { constructingMalus = this; }
    ~MalusConstruction() { constructingMalus = nullptr; }
};

void __fastcall InitMalusStand(MalusInit* op) {
    auto* target = constructingMalus;
    if (target && !target->stand && target->game == op->game && target->room == op->room &&
        target->tile.x == op->x && target->tile.y == op->y && op->object &&
        op->object->dwType == UNIT_OBJECT && op->object->dwTxtFileNo == kMalusClass) {
        target->stand = op->object; // Keep native neutral mode; skip only this quest registration.
        return;
    }
    stockMalusInit(op);
}

json SpawnMalusGuard(void* game, UnitAny* player, ZoneSlot& zone) {
    ServerMonsters::Request spawn;
    spawn.encounterLevel = zone.configuredRow.wMonLvl[0];
    // Normal here means no *additional* rank roll. The stock superunique
    // constructor supplies the Smith's name, rank, AI and Extra Strong modifier.
    spawn.enemies.push_back({kSmithClass, kSmithSuperUnique, ServerMonsters::Rank::Normal, 1});
    json result = ServerMonsters::Execute(game, player, spawn);
    if (!BossRosterMatches(result, spawn.enemies)) {
        const bool uncertain = result.value("status", "") == "partial" || result.value("spawned_count", 0) != 0;
        result["ok"] = false;
        result["cleanup_uncertain"] = uncertain;
        return result;
    }
    json guard = std::move(result["enemies"].front());
    zone.malusGuardId = guard["id"].get<DWORD>();
    zone.malusGuard = FindServerMonster(game, zone.malusGuardId);
    if (!zone.malusGuard || zone.malusGuard->dwTxtFileNo != kSmithClass)
        return {{"ok", false}, {"error", "The Smith's server identity changed"}, {"cleanup_uncertain", true}};
    return {{"ok", true}, {"guard", std::move(guard)}};
}

json CreateMalusEvent(void* game, UnitAny* player, int level, ZoneSlot& zone, RunLayout& layout) {
    const auto* row = D2COMMON_GetObjectTxt(kMalusClass);
    if (!Readable(row, sizeof(ObjectTxt)) || memcmp(row->_1, "HM", 2) ||
        reinterpret_cast<const BYTE*>(row)[0x1B1] != 15 || row->nOperateFn != kMalusOperate)
        return Failure("Malus stand differs from the S14 object profile");
    json guard = nullptr;
    RunTile position{};
    if (!zone.malusGuardDead) {
        json spawn = SpawnMalusGuard(game, player, zone);
        if (!spawn.value("ok", false)) return spawn;
        guard = std::move(spawn["guard"]);
        position = {guard["x"].get<int>(), guard["y"].get<int>()};
    }
    // AutoPos=1 makes native The Smith ignore requested x/y. Place the stand
    // beside his actual tile; check both approaches AND the three exit sites.
    if (!PlanSummitContainers(D2COMMON_GetRoomFromUnit(player), player, level, layout, 1,
            [](unsigned, int) { return RunTile{}; }, guard.is_null() ? nullptr : &position))
        return {{"ok", false}, {"error", "No reachable guarded Malus stand layout"}, {"cleanup_uncertain", !guard.is_null()}};
    MalusConstruction target(game, layout);
    json event = CreateSummitContainers(game, player, level, layout, zone.malusIds,
        [&](unsigned) { return SummitContainerSpec{kMalusClass, kMalusOperate, zone.malusClaimed}; },
        "malus_stand_spawned", "stands");
    if (!event.value("ok", false)) {
        if (!guard.is_null()) event["cleanup_uncertain"] = true;
        return event;
    }
    if (!target.stand || FindServerObject(game, zone.malusIds[0], kMalusClass) != target.stand)
        return {{"ok", false}, {"error", "Malus stand initializer was not authenticated"}, {"cleanup_uncertain", true}};
    event["guard"] = std::move(guard);
    return event;
}

void RecordMalusKill(UnitAny* defender, int level) {
    auto& zone = zoneSlots[level]; // OnNaturalKill checked this game's active zone and death.
    if (defender != zone.malusGuard || defender->dwUnitId != zone.malusGuardId ||
        defender->dwTxtFileNo != kSmithClass) return;
    zone.malusGuardDead = true;
    zone.malusGuard = nullptr;
    RollUberSource(runGame.load(std::memory_order_acquire), runPlayer, defender, zone,
        RoguelikeUberSources::Smith);
}

// Exactly (depth-5)/94 boxes, not a truncated integer percentage. Use a new
// uniform ticket per item, so an intermediate-depth payout can contain both.
constexpr bool MalusBox(unsigned depth, unsigned ticket) {
    return depth >= 99 || (depth > 5 && ticket < depth - 5);
}
static_assert(!MalusBox(1, 0) && !MalusBox(5, 0) && MalusBox(99, 93) && MalusBox(100, 93));
static_assert(MalusBox(6, 0) && !MalusBox(6, 1) && MalusBox(52, 46) && !MalusBox(52, 47));

bool DropMalusRewards(ContainerOperation* op, ZoneSlot& zone) {
    const int level = RoguelikeLoot::RewardItemLevel(zone.configuredRow.wMonLvl[0], zone.depth, zone.testOnly);
    static thread_local std::minstd_rand random(GetTickCount() ^ op->object->dwUnitId);
    std::array<UnitAny*, 5> items{};
    const int count = RoguelikeLoot::DepthReward(
        std::uniform_int_distribution<int>(3, static_cast<int>(items.size()))(random),
        zone.absoluteDepth, static_cast<unsigned>(items.size()));
    for (int i = 0; i < count; ++i) {
        const bool box = MalusBox(zone.depth, std::uniform_int_distribution<unsigned>(0, 93)(random));
        // The clicking player is a stock ground-drop anchor within the stand's native operate range.
        json drop = DropRunMisc(op->game, op->player, nullptr, level, random(), box ? "lbox" : "lpp ",
            nullptr, &items[i]);
        if (!drop.value("ok", false)) {
            bool uncertain = drop.value("cleanup_uncertain", false);
            while (i > 0) if (!RemoveRolledItem(op->game, op->player, items[--i])) uncertain = true;
            zone.malusDrops = nullptr;
            zone.malusClaimed = uncertain; // Retry only after a fully rolled-back batch.
            ++runDropFailureCount;
            runDropError = drop.value("error", "Malus reward placement failed");
            if (uncertain) runDropError += "; stand locked: reward rollback uncertain";
            return false;
        }
        if (zone.testOnly) zone.malusDrops.push_back({{"item_id", drop["item_id"]}, {"code", box ? "lbox" : "lpp"}});
    }
    return true;
}

int __fastcall OperateMalusStand(ContainerOperation* op, int operation) {
    if (!op || !op->object || op->game != zoneGame || op->object->dwTxtFileNo != kMalusClass)
        return stockMalusOperate(op, operation);
    const auto* owner = OwnedContainer(op);
    if (!owner) return stockMalusOperate(op, operation); // The ordinary Barracks quest stand is untouched.
    if (operation != kMalusOperate || !ActiveContainer(op, *owner, Pending::ZoneKind::Malus)) return 0;
    auto& zone = zoneSlots[owner->area];
    if (!zone.malusGuardDead || zone.malusClaimed || op->object->dwMode != 0 ||
        zone.malusIds[0] != owner->unitId || op->player->dwMode == PLAYER_MODE_DEATH ||
        op->player->dwMode == PLAYER_MODE_DEAD) return 0;
    zone.malusClaimed = true; // Before native calls, including reentrant interactions.
    const bool paid = DropMalusRewards(op, zone);
    if (zone.malusClaimed) SetContainerSpent(op->object);
    if (paid) RollUberSource(op->game, op->player, nullptr, zone, RoguelikeUberSources::Malus);
    return paid ? 1 : 0;
}

bool AttachMalusOperator(BYTE* server) {
    // D2Game SHA-256 24b293b8…ef14f53: guard both stock dispatch tables before detouring.
    auto* init = reinterpret_cast<MalusInitFn*>(server + 0x10E050) + 15;
    auto* operate = reinterpret_cast<ContainerOperate*>(server + 0x107BB8) + kMalusOperate;
    constexpr BYTE initPrefix[] = {0x8b,0x01,0x8b,0x80,0xf4,0x10,0,0,0x85,0xc0};
    constexpr BYTE opPrefix[] = {0x51,0x53,0x56,0x57,0x8b,0xf9,0x8b,0x1f};
    if (!Readable(init, sizeof(*init)) || *init != reinterpret_cast<MalusInitFn>(server + 0x34E10) ||
        !Readable(operate, sizeof(*operate)) || *operate != reinterpret_cast<ContainerOperate>(server + 0x65D40) ||
        !Readable(server + 0x34E10, sizeof(initPrefix)) || memcmp(server + 0x34E10, initPrefix, sizeof(initPrefix)) ||
        !Readable(server + 0x65D40, sizeof(opPrefix)) || memcmp(server + 0x65D40, opPrefix, sizeof(opPrefix))) return false;
    stockMalusInit = *init;
    stockMalusOperate = *operate;
    return DetourAttach(reinterpret_cast<void**>(&stockMalusInit), reinterpret_cast<void*>(InitMalusStand)) == NO_ERROR &&
        DetourAttach(reinterpret_cast<void**>(&stockMalusOperate), reinterpret_cast<void*>(OperateMalusStand)) == NO_ERROR;
}
