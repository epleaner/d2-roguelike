// Included in ServerSpawns.cpp after its Summit layout and object ownership helpers.
// S14 Objects.txt: Weapon Rack 1R (106, OperateFn 20), Armor Stand 1R (104, 19).
using RoguelikeSummitGeometry::WeaponRack;
constexpr DWORD ArmoryRackClass(unsigned index) { return WeaponRack(index) ? 106u : 104u; }
bool IsArmoryRackClass(DWORD id) { return id == 104 || id == 106; }

// Keep all actors in one rigid shape and preserve the Summit exit triangle.
template<class Offset>
bool PlanSummitContainers(Room1* current, UnitAny* player, int level, RunLayout& layout,
    unsigned count, Offset offset, const RunTile* guard = nullptr) {
    if (!PlanSummitForgeLayout(current, player, level, 0, layout)) return false;
    Level* area = current->pRoom2->pLevel;
    RoguelikeSummitGeometry::Tile center{};
    if (guard) {
        if (count >= layout.actors.size()) return false;
        center = {guard->x, guard->y};
        layout.actors[count] = *guard; // Also certify an approach to the live guard.
    } else if (!RoguelikeSummitGeometry::WorldCenter(area->dwPosX, area->dwPosY,
            area->dwSizeX, area->dwSizeY, center, zoneSlots[level].preset, zoneSlots[level].smallPreset)) return false;
    ChoiceFloor floor;
    const RunTile entry{player->pPath->xPos, player->pPath->yPos};
    if (!BuildChoiceFloor(area, entry, floor)) return false;
    const ZoneSlot& zone = zoneSlots[level];
    const int exitClearance = zone.preset == &RoguelikeSummitGeometry::kImbueHall ? 10 : 5;
    std::vector<BYTE> free(floor.owners.size()); // 0 unknown, 1 blocked, 2 usable
    std::vector<BYTE> visited(floor.owners.size());
    std::vector<size_t> queue;
    auto containerRoom = [&](const RunTile& tile) -> Room1* {
        if (!floor.Contains(tile.x, tile.y)) return nullptr;
        const size_t cell = floor.Index(tile.x, tile.y);
        const uint16_t owner = floor.owners[cell];
        if (!owner || owner == UINT16_MAX) return nullptr;
        const ChoiceFloor::Room& target = floor.rooms[owner - 1];
        if (!free[cell]) {
            const bool held = std::any_of(zone.summitRoomLeases.begin(),
                zone.summitRoomLeases.begin() + zone.summitRoomLeaseCount,
                [&](const auto& lease) { return lease.held && !lease.releaseAttempted &&
                    lease.room2 == target.room->pRoom2; });
            const bool nearExit = std::any_of(layout.portals.begin(), layout.portals.end(),
                [&](const RunTile& exit) { return RunTileDistance(tile, exit) < exitClearance; });
            free[cell] = held && !nearExit && RunTileFree(target.room, target.map,
                tile.x, tile.y) ? 2 : 1;
        }
        return free[cell] == 2 ? target.room : nullptr;
    };
    layout.actorCount = count + (guard != nullptr);
    auto tryShape = [&](int midX, int midY, int step) {
        for (unsigned i = 0; i < count; ++i) {
            const RunTile delta = offset(i, step);
            const RunTile tile{midX + delta.x, midY + delta.y};
            Room1* room = containerRoom(tile);
            if (!room) return false;
            layout.actors[i] = tile;
            layout.actorRooms[i] = room;
        }
        // Clear actor sites alone can straddle walls. Require open floor
        // throughout the formation, including the interior of each ring.
        if (zone.smallPreset) {
            RunTile lo = layout.actors[0], hi = lo;
            for (unsigned i = 1; i < count; ++i) {
                const RunTile tile = layout.actors[i];
                lo.x = (std::min)(lo.x, tile.x); lo.y = (std::min)(lo.y, tile.y);
                hi.x = (std::max)(hi.x, tile.x); hi.y = (std::max)(hi.y, tile.y);
            }
            for (int y = lo.y; y <= hi.y; ++y) for (int x = lo.x; x <= hi.x; ++x) {
                const auto owner = floor.owners[floor.Index(x, y)];
                if (!owner || owner == UINT16_MAX) return false;
            }
        }
        return ChoicePortalsAccessible(floor, entry, layout, visited, queue);
    };
    // Prefer the wider spacing. Try both sides of the landing and keep the
    // actual footprint off Room1 seams; never scatter actors to make them fit.
    // The wide ring reaches behind the palace's foreground wall.
    const int maxStep = zone.preset == &RoguelikeSummitGeometry::kPalace ? 3 : 4;
    const bool ring = count == RoguelikeSummitGeometry::ContainerRing{}.size() && !guard;
    for (int step = maxStep; step >= (ring ? 2 : 3); --step) {
        for (int radius = guard ? 3 : 0; radius <= (guard ? 6 : 12); ++radius) {
            for (int dy = -radius; dy <= radius; ++dy) {
                for (int dx = -radius; dx <= radius; ++dx) {
                    if ((std::max)(std::abs(dx), std::abs(dy)) == radius &&
                        tryShape(center.x + dx, center.y + dy, step)) {
                        layout.actorCount = count; // Only the new containers need constructing.
                        return true;
                    }
                }
            }
        }
    }
    return false;
}

bool PlanArmoryLayout(Room1* current, UnitAny* player, int level, RunLayout& layout) {
    for (bool compact : {false, true}) {
        if (PlanSummitContainers(current, player, level, layout, kArmoryRackCount,
                [compact](unsigned i, int step) {
                    const auto delta = RoguelikeSummitGeometry::ArmoryRackOffset(i, step, compact);
                    return RunTile{delta.x, delta.y};
                })) return true;
    }
    return false;
}

// The native rack operators generate stock loot from room + coordinates, NOT
// from a Drop.unit pointing at the rack. Intercept before that loss of identity,
// rather than suppressing unrelated ground drops in the same room or frame.
struct ContainerOperation { void* game; UnitAny* object; UnitAny* player; };
using ContainerOperate = int (__fastcall*)(ContainerOperation*, int);
using ContainerChangeMode = void (__stdcall*)(UnitAny*, int);
ContainerOperate armoryStockArmor = nullptr, armoryStockWeapon = nullptr;
ContainerChangeMode containerChangeMode = nullptr;

void SetContainerSpent(UnitAny* object) {
    // Final native opened mode; also used to restore spent containers on reload.
    containerChangeMode(object, 2);
    object->dwFlags &= ~UNITFLAG_SELECTABLE;
}

const RunOwnedObject* OwnedContainer(ContainerOperation* op) {
    for (size_t i = 0; i < runOwnedObjectCount; ++i) {
        const auto& record = runOwnedObjects[i];
        if (record.game == op->game && record.unit == op->object &&
            record.unitId == op->object->dwUnitId && record.classId == op->object->dwTxtFileNo)
            return &record;
    }
    return nullptr;
}

bool ActiveContainer(ContainerOperation* op, const RunOwnedObject& owner, Pending::ZoneKind kind) {
    const int level = static_cast<int>(owner.area); // bounded by RecordRunOwnedObject
    const ZoneSlot& zone = zoneSlots[level];
    return op->player && op->player == runPlayer && op->player->dwUnitId == owner.playerId &&
        op->game == runGame.load(std::memory_order_acquire) &&
        level == runStage.load(std::memory_order_acquire) && zone.configured &&
        zone.kind == kind && runCleared[level] && runError.empty() &&
        RunOwnedObjectMatches(op->game, owner, op->object) && PortalArea(op->player, level) &&
        ObservationTelemetry::MatchesContext(runEpoch, op->game, op->player) &&
        D2COMMON_GetUnitDistance(op->player, op->object) < 9;
}

template<int ExpectedOperation>
int __fastcall OperateArmoryRack(ContainerOperation* op, int operation) {
    const auto stock = ExpectedOperation == 19 ? armoryStockArmor : armoryStockWeapon;
    // The caller passes engine-owned operation/game/unit records, exactly as
    // it did to stock. Authenticate the spawn identity before claiming a call.
    if (!op || !op->object || op->game != zoneGame ||
        !IsArmoryRackClass(op->object->dwTxtFileNo)) return stock(op, operation);
    const RunOwnedObject* owner = OwnedContainer(op);
    if (!owner) return stock(op, operation); // Includes ordinary racks of the identical class.
    if (!ActiveContainer(op, *owner, Pending::ZoneKind::Armory)) return 0;
    ZoneSlot& zone = zoneSlots[owner->area];
    auto found = std::find(zone.armoryRackIds.begin(), zone.armoryRackIds.end(), owner->unitId);
    if (found == zone.armoryRackIds.end()) return 0;
    const unsigned index = static_cast<unsigned>(found - zone.armoryRackIds.begin());
    if (ArmoryRackClass(index) != owner->classId || operation != ExpectedOperation ||
        ExpectedOperation != (WeaponRack(index) ? 20 : 19)) return 0;
    int& remaining = zone.armoryRemaining[index];
    if (remaining == -1 || op->object->dwMode != 0) return 0;
    // Old untouched racks store zero. A clean partial failure owes one item,
    // including after save/reload. Keep the rack claimed during both constructors.
    int owed = remaining ? remaining : 2;
    remaining = -1;
    std::minstd_rand random(GetTickCount() ^ owner->playerId ^ owner->unitId ^
        static_cast<DWORD>(runActiveSerial));
    for (; owed > 0; --owed) {
        json item;
        if (!DropArmoryRackItem(op->game, op->player, op->object, WeaponRack(index),
                owed == 2, zone.absoluteDepth, random, zone.testOnly ? &item : nullptr)) {
            if (runError.empty()) remaining = owed == 2 ? 0 : 1;
            return 0;
        }
        if (zone.testOnly) zone.armoryRackDrops[index].push_back(std::move(item));
    }
    SetContainerSpent(op->object);
    return 1;
}

// Join the existing client/drop Detours transaction. Keep each original
// trampoline for that handler's unowned calls. The native dispatcher passes
// ECX = op, EDX = OperateFn. Authenticate its table and the mode import.
bool AttachArmoryRackOperators(BYTE* server) {
    constexpr DWORD armorRva = 0x6B2E0, weaponRva = 0x6B280, tableRva = 0x107BB8;
    const BYTE armorPrefix[] = {0x83,0xec,0x08,0x56,0x8b,0xf1,0x8b,0x46,0x04};
    const BYTE weaponPrefix[] = {0x83,0xec,0x08,0x57,0x8b,0xf9,0x8b,0x47,0x04};
    auto* table = reinterpret_cast<ContainerOperate*>(server + tableRva);
    auto mode = reinterpret_cast<ContainerChangeMode>(GetProcAddress(GetModuleHandleA("D2Common.dll"),
        MAKEINTRESOURCEA(11090)));
    if (!mode || !Readable(server + 0xF8300, sizeof(mode)) ||
        mode != *reinterpret_cast<ContainerChangeMode*>(server + 0xF8300) ||
        !Readable(table + 19, 2 * sizeof(ContainerOperate)) ||
        table[19] != reinterpret_cast<ContainerOperate>(server + armorRva) ||
        table[20] != reinterpret_cast<ContainerOperate>(server + weaponRva) ||
        !Readable(server + armorRva, sizeof(armorPrefix)) ||
        !Readable(server + weaponRva, sizeof(weaponPrefix)) ||
        memcmp(server + armorRva, armorPrefix, sizeof(armorPrefix)) ||
        memcmp(server + weaponRva, weaponPrefix, sizeof(weaponPrefix))) return false;
    containerChangeMode = mode;
    armoryStockArmor = table[19]; armoryStockWeapon = table[20];
    return DetourAttach(reinterpret_cast<void**>(&armoryStockArmor),
               reinterpret_cast<void*>(OperateArmoryRack<19>)) == NO_ERROR &&
           DetourAttach(reinterpret_cast<void**>(&armoryStockWeapon),
               reinterpret_cast<void*>(OperateArmoryRack<20>)) == NO_ERROR;
}

UnitAny* ConstructSummitContainer(const BYTE* factory, void* game, Room1* room,
    int objectClass, int x, int y) {
    UnitAny* rack = nullptr;
    __asm {
        push 0
        push 0
        push 1
        push room
        push game
        push y
        push x
        mov ecx, 2
        mov edx, objectClass
        call factory
        mov rack, eax
    }
    return rack;
}

struct SummitContainerSpec { DWORD classId; int operation; bool spent; };

template<size_t N, class Spec>
json CreateSummitContainers(void* game, UnitAny* player, int level, const RunLayout& layout,
    std::array<DWORD, N>& ids, Spec spec, const char* status, const char* listKey) {
    const BYTE* server = reinterpret_cast<const BYTE*>(GetModuleHandleA("D2Game.dll"));
    const BYTE signature[] = {0x83,0xec,0x08,0x56,0x57,0x8b,0xf9};
    if (!unitNameInstalled || !containerChangeMode || !server ||
        !Readable(server + 0xE1D90, sizeof(signature)) ||
        memcmp(server + 0xE1D90, signature, sizeof(signature)) ||
        layout.actorCount != N || kRunOwnedObjectCapacity - runOwnedObjectCount < N)
        return Failure("Summit container construction or operation binding unavailable");
    json objects = json::array();
    auto rollback = [&](const char* reason, bool uncertain = false) {
        json failure = Failure(reason);
        // No portals have been published yet. Remove the tracked prefix while
        // its rooms are leased; the generic remover releases leases afterwards.
        if (!uncertain) {
            json cleanup = RemoveRunOwnedObjects(game, player, level);
            uncertain = !cleanup.value("ok", false);
            failure["cleanup"] = std::move(cleanup);
        }
        failure["cleanup_uncertain"] = uncertain;
        return failure;
    };
    for (unsigned i = 0; i < N; ++i) {
        const SummitContainerSpec object = spec(i);
        const ObjectTxt* text = D2COMMON_GetObjectTxt(object.classId);
        if (!Readable(text, sizeof(ObjectTxt)) || text->nOperateFn != object.operation)
            return rollback("Summit container record differs from the S14 profile");
        Room1* room = layout.actorRooms[i];
        const RunTile tile = layout.actors[i];
        if (!RunTileFree(room, room->Coll, tile.x, tile.y))
            return rollback("planned Summit container tile became occupied");
        UnitAny* rack = ConstructSummitContainer(server + 0xE1D90, game, room, object.classId, tile.x, tile.y);
        if (!rack) return rollback("Summit container constructor returned no unit");
        if (!Readable(rack, sizeof(UnitAny)) || rack->dwType != UNIT_OBJECT ||
            rack->dwTxtFileNo != object.classId || !rack->dwUnitId)
            return rollback("Summit container constructor returned an unauthenticated unit", true);
        const DWORD id = rack->dwUnitId;
        if (FindServerObject(game, id, object.classId) != rack ||
            !RecordRunOwnedObject(game, player, rack, level)) {
            const bool removed = RemoveOwnedObject(game, player, id, rack);
            return rollback("Summit container could not be registered", !removed);
        }
        ids[i] = id;
        if (rack->pObjectPath->pRoom1 != room ||
            rack->pObjectPath->dwPosX != tile.x || rack->pObjectPath->dwPosY != tile.y ||
            !Readable(rack->pObjectData, sizeof(ObjectData)) ||
            rack->pObjectData->pTxt != text)
            return rollback("Summit container placement or operation changed");
        if (rack->dwMode != 0) return rollback("Summit container neutral mode not established");
        if (object.spent) SetContainerSpent(rack);
        objects.push_back({{"object_id", id}, {"class_id", object.classId},
            {"x", tile.x}, {"y", tile.y}, {"spent", object.spent}});
    }
    return {{"ok", true}, {"status", status}, {listKey, std::move(objects)}};
}

json CreateArmoryEvent(void* game, UnitAny* player, int level, ZoneSlot& zone,
    const RunLayout& layout) {
    return CreateSummitContainers(game, player, level, layout, zone.armoryRackIds,
        [&](unsigned i) { return SummitContainerSpec{ArmoryRackClass(i), WeaponRack(i) ? 20 : 19,
            zone.armoryRemaining[i] == -1}; }, "armory_racks_spawned", "racks");
}
