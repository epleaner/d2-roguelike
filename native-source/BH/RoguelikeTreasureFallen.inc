// S14 Patch 2: treasurefallenMap is NOT an ordinary Fallen. ProjectDiablo's
// AI slot 6 tests MonStats.wAiP8_H directly (RVA 35A46A, all difficulties),
// escapes its target (35A683), and casts Skill1/Blink when pinned (35A61E).
constexpr DWORD kTreasureFallenClass = 945, kTreasureTowerClass = 372;
struct TreasureSpell { const char* element; WORD skill, missile; };
constexpr std::array<TreasureSpell, 4> kTreasureSpells{{
    {"fire", 203, 283}, {"cold", 39, 59}, {"lightning", 38, 56}, {"poison", 201, 203}
}};

std::array<DWORD, 4> TreasureTowerIds(unsigned level) {
    std::array<DWORD, 4> ids{};
    for (size_t i = 0; i < ids.size(); ++i) {
        const DWORD encoded = treasureTowerGuids[level][i].load(std::memory_order_acquire);
        if (encoded) ids[i] = encoded - 1;
    }
    return ids;
}

// The original skill 203 sequence and targeting run unchanged on both sides.
// Its server dofunc 105 and client dofunc 60 each build a stack-local missile
// request and make exactly one constructor call per projectile. Substitute the
// native projectile AND its source skill, preserving the owner, level and path.
struct TreasureMissileParams {
    DWORD flags;
    UnitAny *owner, *origin, *target;
    int missile, x, y, dx, dy, gfxArg, velocity, skill;
    DWORD remainingParams[9];
    void* init;
    int initArg;
};
static_assert(offsetof(TreasureMissileParams, missile) == 0x10 &&
    offsetof(TreasureMissileParams, skill) == 0x2c &&
    offsetof(TreasureMissileParams, init) == 0x54 &&
    sizeof(TreasureMissileParams) == 0x5c, "pinned missile constructor ABI");

void *serverBoltInit = nullptr, *clientBoltInit = nullptr;
void __fastcall SelectTreasureMissile(void* serverGame, TreasureMissileParams* shot, int shotsLeft) {
    void* game = runGame.load(std::memory_order_acquire);
    UnitAny* owner = shot->owner;
    if (!game || (serverGame && serverGame != game) || shot->missile != kTreasureSpells[0].missile ||
        !owner || owner->dwType != UNIT_MONSTER || owner->dwTxtFileNo != kTreasureTowerClass) return;
    auto* room = owner->pPath ? owner->pPath->pRoom1 : nullptr;
    if (!room || !room->pRoom2 || !room->pRoom2->pLevel) return;
    const DWORD level = room->pRoom2->pLevel->dwLevelNo;
    const DWORD encoded = owner->dwUnitId + 1;
    if (!encoded || level >= treasureTowerGuids.size()) return;
    for (size_t i = 1; i < kTreasureSpells.size(); ++i) {
        if (treasureTowerGuids[level][i].load(std::memory_order_acquire) != encoded) continue;
        shot->missile = kTreasureSpells[i].missile;
        shot->skill = kTreasureSpells[i].skill;
        if (shot->skill == 38) {
            // The missile row supplies the art and damage; the native initializer
            // seeds each bolt separately and builds its winding path.
            shot->init = serverGame ? serverBoltInit : clientBoltInit;
            shot->initArg = shotsLeft - 1;
        }
        return;
    }
}

void *stockServerTowerShot = nullptr, *stockClientTowerShot = nullptr;
__declspec(naked) void TreasureServerShot() {
    __asm {
        pushad
        push edi // Remaining shots in this native volley (including this one).
        // ECX=game, EDX=&params, already in fastcall order.
        call SelectTreasureMissile
        popad
        jmp dword ptr [stockServerTowerShot]
    }
}
__declspec(naked) void TreasureClientShot() {
    __asm {
        pushad
        push edi
        mov edx, ecx
        xor ecx, ecx
        call SelectTreasureMissile
        popad
        jmp dword ptr [stockClientTowerShot]
    }
}

bool AttachTreasureTowerCasts(BYTE* server, BYTE* client) {
    constexpr BYTE srv[] = {0x89,0x44,0x24,0x3c,0xe8,0x6d,0xa9,0xfb,0xff,0x03,0x74,0x24,0x10};
    constexpr BYTE clt[] = {0x89,0x54,0x24,0x40,0xe8,0xb4,0xb1,0x05,0x00,0x03,0x5c,0x24,0x10};
    if (!server || !client || !Readable(server + 0xb4fba, sizeof(srv)) ||
        memcmp(server + 0xb4fba, srv, sizeof(srv)) || !Readable(client + 0x57f33, sizeof(clt)) ||
        memcmp(client + 0x57f33, clt, sizeof(clt))) return false;
    // Resolve only the initializer referenced by each pinned Charged Bolt cast.
    serverBoltInit = server + 0x41f50;
    clientBoltInit = client + 0x73b60;
    if (memcmp(server + 0x43c34, &serverBoltInit, sizeof(serverBoltInit)) ||
        memcmp(client + 0x74b94, &clientBoltInit, sizeof(clientBoltInit))) return false;
    stockServerTowerShot = server + 0xb4fbe;
    stockClientTowerShot = client + 0x57f37;
    return DetourAttach(&stockServerTowerShot, reinterpret_cast<void*>(TreasureServerShot)) == NO_ERROR &&
        DetourAttach(&stockClientTowerShot, reinterpret_cast<void*>(TreasureClientShot)) == NO_ERROR;
}

bool PlanTreasureFallenLayout(Room1* current, UnitAny* player, int level, RunLayout& layout) {
    auto& zone = zoneSlots[level];
    if (!zone.fallenCount) {
        static thread_local std::minstd_rand random(GetTickCount() ^ player->dwUnitId);
        zone.fallenCount = std::uniform_int_distribution<unsigned>(2, 3)(random);
    }
    if (zone.fallenCount < 2 || zone.fallenCount > 3) return false;
    if (zone.tiny && zone.tiny->Compact())
        return PlanSummitContainers(current, player, level, layout,
            kTreasureSpells.size() + zone.fallenCount, CompactEventOffset);
    // Opposed pairs fire across an open central lane.
    return PlanSummitContainers(current, player, level, layout, kTreasureSpells.size() + zone.fallenCount,
        [](unsigned i, int step) {
            const int offsets[][2] = {{-2,-1}, {2,1}, {-2,1}, {2,-1}, {0,-1}, {0,1}, {0,0}};
            return RunTile{step * offsets[i][0], step * offsets[i][1]};
        });
}

bool TreasureHuntRows() {
    const auto* table = Tables();
    if (!table || !table->pMonStatsTxt || table->dwMonStatsRecs <= kTreasureFallenClass ||
        !table->pSkillsTxt || table->dwSkillsRecs <= 357 || !originalNaturalDrop) return false;
    const auto& runner = table->pMonStatsTxt[kTreasureFallenClass];
    const auto& tower = table->pMonStatsTxt[kTreasureTowerClass];
    const auto& volley = table->pSkillsTxt[kTreasureSpells[0].skill];
    for (size_t i = 1; i < kTreasureSpells.size(); ++i) {
        const auto& spell = kTreasureSpells[i];
        const auto& row = table->pSkillsTxt[spell.skill];
        if (!Readable(&row, sizeof(row)) || row.wSkillId != spell.skill) return false;
        // Charged Bolt uses the A missile slot on both sides; the other two
        // projectile spells use the primary slot.
        if (spell.skill == 38) {
            if (row.wSrvMissileA != spell.missile || row.wCltMissileA != spell.missile) return false;
        } else if (row.wSrvMissile != spell.missile || row.wCltMissile != spell.missile) return false;
    }
    return Readable(&runner, sizeof(runner)) && Readable(&tower, sizeof(tower)) &&
        Readable(&volley, sizeof(volley)) && runner.wId == kTreasureFallenClass &&
        runner.wBaseId == 19 && runner.wAI == 6 && runner.wAiP8_H == 1 &&
        runner.wSkill1 == 357 && runner.bSk1lvl == 7 && runner.wVelocity &&
        tower.wId == kTreasureTowerClass && tower.wAI == 94 && tower.wSkill1 == 203 &&
        tower.bSk1lvl && tower.wAiP2 && tower.wAiP4 && volley.wSkillId == 203 &&
        volley.wSrvDoFunc == 105 && volley.wSrvMissileA == 283 &&
        volley.wCltDoFunc == 60 && volley.wCltMissileA == 283;
}

json CreateTreasureFallenEvent(void* game, UnitAny* player, int level, ZoneSlot& zone,
    const RunLayout& layout) {
    if (!TreasureHuntRows() || layout.actorCount != kTreasureSpells.size() + zone.fallenCount ||
        zone.fallenCount < 2 || zone.fallenCount > zone.fallenIds.size())
        return Failure("Treasure Fallen roster or native elemental volleys unavailable");
    json event = {{"ok", true}, {"status", "treasure_fallen_spawned"}, {"actors", json::array()}};
    ServerMonsters::Request request;
    request.encounterLevel = zone.configuredRow.wMonLvl[0];
    request.enemies.push_back({0, -1, ServerMonsters::Rank::Normal, 1});
    for (unsigned i = 0; i < layout.actorCount; ++i) {
        const bool runner = i >= kTreasureSpells.size();
        const unsigned slot = runner ? i - static_cast<unsigned>(kTreasureSpells.size()) : i;
        if (runner && (zone.fallenKilledMask & (1u << slot))) continue;
        const DWORD kind = runner ? kTreasureFallenClass : kTreasureTowerClass;
        const RunTile tile = layout.actors[i];
        ServerMonsters::Request::PlannedSpawn planned{tile.x, tile.y};
        request.enemies.front().classId = static_cast<int>(kind);
        request.planned = &planned;
        const json result = ServerMonsters::Execute(game, player, request);
        UnitAny* unit = planned.unit;
        if (unit && runner) {
            // ProjectDiablo RVA 384459 explicitly honors UNITFLAG_NO_TREASURE
            // before the native damage spill. Death TC checks the same bit.
            // Do not change the global monster row or any ordinary class-945 unit.
            unit->dwFlags |= UNITFLAG_NO_TREASURE;
            zone.fallenUnits[slot] = unit;
            zone.fallenIds[slot] = unit->dwUnitId;
        }
        if (!unit || !result.value("ok", false) || !result.value("group_observation_complete", false) ||
            result.value("created_unit_count", 0) != 1 || unit->pPath->pRoom1 != layout.actorRooms[i]) {
            return {{"ok", false}, {"error", "Treasure Fallen set-piece constructor did not confirm the planned actor"},
                {"slot", i}, {"detail", result}, {"cleanup_uncertain", i != 0 || unit || result.value("status", "") == "partial"}};
        }
        event["actors"].push_back({{"unit_id", unit->dwUnitId}, {"class_id", kind},
            {"slot", slot}, {"x", tile.x}, {"y", tile.y}});
        if (!runner) {
            const auto& spell = kTreasureSpells[slot];
            treasureTowerGuids[level][slot].store(unit->dwUnitId + 1, std::memory_order_release);
            auto& actor = event["actors"].back();
            actor["element"] = spell.element;
            actor["projectile_skill_id"] = spell.skill;
            actor["missile_id"] = spell.missile;
        }
    }
    return event;
}

int OwnedTreasureFallen(const ZoneSlot& zone, const UnitAny* unit) {
    if (!unit || unit->dwType != UNIT_MONSTER || unit->dwTxtFileNo != kTreasureFallenClass) return -1;
    for (unsigned i = 0; i < zone.fallenCount; ++i)
        if (zone.fallenUnits[i] == unit && zone.fallenIds[i] == unit->dwUnitId) return static_cast<int>(i);
    return -1;
}

bool SuppressTreasureFallenDrop(void* game, Drop* drop) {
    if (!game || game != runGame.load(std::memory_order_acquire)) return false;
    const int level = runStage.load(std::memory_order_acquire);
    if (level < 13 || level > 254 || zoneSlots[level].kind != Pending::ZoneKind::TreasureFallen ||
        !Readable(drop, sizeof(Drop)) || drop->game != game || drop->spawnType != ITEM_MODE_ON_GROUND ||
        !Readable(drop->unit, sizeof(UnitAny))) return false;
    return OwnedTreasureFallen(zoneSlots[level], drop->unit) >= 0;
}

// Exact misc codes only. Runes share Socketables' boosted weights and ceiling;
// jewels roll genuine native magic/rare affixes. The other rewards are the
// actual S14 Puzzlepiece, Demonic Cube (imrn, NOT box), and craft infusions.
DWORD TreasureFallenRewardCode(int itemLevel, std::minstd_rand& random, int absoluteDepth) {
    using MerchantQuality::ItemTypeCode;
    const unsigned roll = std::uniform_int_distribution<unsigned>(0, 99)(random);
    if (roll < RoguelikeLoot::kTreasureFallenRunePercent) {
        const auto ceilingRoll = std::uniform_int_distribution<unsigned>(
            0, RoguelikeLoot::kBasisPoints - 1)(random);
        const unsigned rune = 1 + RoguelikeLoot::SocketablesRuneTierForRoll(
            itemLevel, ceilingRoll, random(), nullptr, absoluteDepth);
        return ItemTypeCode('r', char('0' + rune / 10), char('0' + rune % 10), ' ');
    }
    if (roll < 66) return ItemTypeCode('j','e','w',' ');
    if (roll < 74) return ItemTypeCode('l','p','p',' ');
    if (roll < 88) return ItemTypeCode('i','m','r','n');
    using C = MerchantQuality::Category;
    constexpr std::array<C, 7> recipes{{C::CraftBlood, C::CraftCaster, C::CraftHitpower,
        C::CraftSafety, C::CraftVampiric, C::CraftBountiful, C::CraftPrismatic}};
    return MerchantQuality::CraftInfusionCode(recipes[std::uniform_int_distribution<size_t>(0, recipes.size()-1)(random)]);
}

void SpillTreasureFallen(void* game, UnitAny* player, UnitAny* runner, ZoneSlot& zone,
    unsigned count, const char* phase) {
    static thread_local std::minstd_rand random(GetTickCount() ^ runner->dwUnitId);
    const int level = RoguelikeLoot::RewardItemLevel(zone.configuredRow.wMonLvl[0], zone.depth, zone.testOnly);
    for (unsigned i = 0; i < count; ++i) {
        const DWORD code = TreasureFallenRewardCode(level, random, zone.absoluteDepth);
        int baseId = -1;
        const auto* base = D2COMMON_GetItemTextFromItemCode(code, &baseId);
        if (!Readable(base, sizeof(ItemsTxt)) || baseId < 0 || base->dwcode != code ||
            base->binvwidth != 1 || base->binvheight != 1 || !base->bspawnable || base->bquest) {
            ++runDropFailureCount;
            runDropError = "Treasure Fallen reward is not an exact spawnable 1x1 base";
            continue;
        }
        const bool jewel = code == MerchantQuality::ItemTypeCode('j','e','w',' ');
        const int quality = jewel ? (random() % 100 < RoguelikeLoot::DepthReward(
            25, zone.absoluteDepth, 100) ? 6 : 4) : 2;
        // DropRunMisc authenticates the misc-table index, uses the original
        // constructor, and rechecks actual base, quality and ground mode.
        const json item = DropRunMisc(game, player, runner, level, random(), base->szCode,
            nullptr, nullptr, quality, jewel);
        if (!item.value("ok", false)) {
            ++runDropFailureCount;
            runDropError = item.value("error", "Treasure Fallen reward placement failed");
            if (item.value("cleanup_uncertain", false)) { runDropError += "; cleanup uncertain"; return; }
        } else if (zone.testOnly) {
            zone.fallenDrops.push_back({{"item_id", item["item_id"]}, {"code", Code(*base)},
                {"width", base->binvwidth}, {"height", base->binvheight}, {"quality", quality},
                {"runner_id", runner->dwUnitId}, {"phase", phase}});
        }
    }
}

void TickTreasureFallen(void* game, UnitAny* player, int level) {
    auto& zone = zoneSlots[level];
    for (unsigned i = 0; i < zone.fallenCount; ++i) {
        const unsigned bit = 1u << i;
        if ((zone.fallenHalfMask | zone.fallenKilledMask) & bit) continue;
        UnitAny* unit = FindServerMonster(game, zone.fallenIds[i]);
        if (!unit || unit != zone.fallenUnits[i] || unit->dwTxtFileNo != kTreasureFallenClass) continue;
        const DWORD hp = D2COMMON_GetUnitStat(unit, STAT_HP, 0);
        if (!hp || hp > D2COMMON_GetUnitStat(unit, STAT_MAXHP, 0) / 2) continue;
        zone.fallenHalfMask |= bit; // Reserve before re-entering item creation.
        SpillTreasureFallen(game, player, unit, zone, 1, "half");
    }
}

void AwardTreasureFallen(void* game, UnitAny* player, UnitAny* defender, int level) {
    auto& zone = zoneSlots[level];
    const int slot = OwnedTreasureFallen(zone, defender);
    if (slot < 0) return;
    const unsigned bit = 1u << slot;
    if (zone.fallenKilledMask & bit) return;
    const bool missedHalf = !(zone.fallenHalfMask & bit);
    const bool cleared = RoguelikeUberSources::ClaimLast(zone.fallenKilledMask, slot, zone.fallenCount);
    zone.fallenHalfMask |= bit;
    // A one-shot between settlement frames still earns the full chase bounty.
    SpillTreasureFallen(game, player, defender, zone, missedHalf ? 4u : 3u, "death");
    std::minstd_rand chase(GetTickCount() ^ (defender->dwUnitId * 2654435761u) ^ 0x74bc392du);
    chase.discard(1);
    if (runError.empty() && RollChaseMaterial(chase, RoguelikeLoot::kMirrorOneIn, zone.absoluteDepth))
        DropChaseMaterial(game, player, defender, "llmr", chase());
    if (cleared) RollUberSource(game, player, defender, zone, RoguelikeUberSources::Fallen);
}
