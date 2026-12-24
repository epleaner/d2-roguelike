// Server thread, immediately after the one-way transfer. Never unlink or free
// compressed records ourselves: let the pinned room initializer consume them.
namespace ArenaRetirement {
using Kind = Pending::ZoneKind;

// Same S14 list as AreaPopulation (PrepareRoomClear verifies its bindings).
// D2Game 200E0 restores monsters, unlinks by subtile origin (1EA40), then
// restores items and other units. The payloads belong exclusively to D2Game.
struct StoredRoom {
    int x, y;
    void *items, *monsters, *other;
    StoredRoom* next;
};
static_assert(sizeof(StoredRoom) == 0x18 && offsetof(StoredRoom, next) == 0x14);

struct Room {
    Room2* metadata;
    DWORD x, y;
    bool restore, pinned;

    bool Matches(Level* level) const {
        return Readable(metadata, sizeof(Room2)) && metadata->pLevel == level &&
            metadata->dwPosX == x && metadata->dwPosY == y;
    }
    // Same reference counter and paired calls as the Summit leases. Only
    // acquire missing active rooms; already active rooms are engine-owned.
    const WORD* References() const {
        return reinterpret_cast<const WORD*>(reinterpret_cast<const BYTE*>(metadata) + 0x0E);
    }
};

struct Rooms {
    Act* act;
    Level* level;
    int source;
    std::array<Room, 512> rooms{};
    size_t count = 0;
    size_t pinned = 0;

    ~Rooms() { if (pinned) Release(); }

    bool Catalog() {
        for (Room2* r = level->pRoom2First; r; r = r->pRoom2Next) {
            if (count == rooms.size() || !Readable(r, sizeof(Room2)) || r->pLevel != level ||
                !r->dwSizeX || !r->dwSizeY || r->dwPosX > INT_MAX / 5 || r->dwPosY > INT_MAX / 5)
                return false;
            for (size_t i = 0; i < count; ++i)
                if (rooms[i].x == r->dwPosX && rooms[i].y == r->dwPosY) return false;
            rooms[count++] = {r, r->dwPosX, r->dwPosY, false, false};
        }
        return count != 0;
    }

    bool CheckStored(void* game, bool discover) {
        const auto* heads = reinterpret_cast<StoredRoom* const*>(static_cast<const BYTE*>(game) + 0xD8);
        unsigned seen = 0;
        for (const StoredRoom* list = heads[act->dwAct]; list; list = list->next) {
            if (++seen > 2048 || !Readable(list, sizeof(StoredRoom))) return false;
            for (size_t i = 0; i < count; ++i) {
                Room& room = rooms[i];
                if (list->x != int(room.x * 5) || list->y != int(room.y * 5)) continue;
                if (!discover || room.restore) return false;
                room.restore = true;
                break;
            }
        }
        return true;
    }

    bool Restore(void* game, std::string& error) {
        for (size_t i = 0; i < count; ++i) {
            Room& room = rooms[i];
            if (!room.restore) continue; // Don't populate untouched event terrain.
            if (!room.Matches(level)) return false;
            if (!room.metadata->pRoom1) {
                const WORD* refs = room.References();
                const WORD before = *refs;
                if (before == UINT16_MAX) return false;
                D2COMMON_AddRoomData(act, source, room.x, room.y, nullptr);
                if (!room.Matches(level) || *refs != before + 1) return false;
                room.pinned = true;
                ++pinned;
            }
            Room1* active = room.metadata->pRoom1;
            if (!Readable(active, sizeof(Room1)) || active->pRoom2 != room.metadata ||
                !ServerMonsters::ActivateRoomForRetirement(game, active, error)) return false;
        }
        return CheckStored(game, false);
    }

    bool Release() {
        bool ok = true;
        for (size_t i = count; i && pinned; --i) {
            Room& room = rooms[i - 1];
            if (!room.pinned) continue;
            --pinned;
            if (!room.Matches(level) || !*room.References()) { ok = false; continue; }
            const WORD before = *room.References();
            D2COMMON_RemoveRoomData(act, source, room.x, room.y, nullptr);
            if (!room.Matches(level) || *room.References() != before - 1) ok = false;
        }
        return ok;
    }
};

bool Companion(const UnitAny* unit) {
    return (unit->dwFlags & (UNITFLAG_HIRELING | UNITFLAG_PET)) ||
        (unit->dwOwnerType == UNIT_PLAYER && ((unit->dwFlags2 & UNITFLAGEX_OWNED) ||
            (unit->dwOwnerId && unit->dwOwnerId != UINT32_MAX)));
}

enum class Action { Keep, Remove, Reject };
Action ObjectAction(int source, UnitAny* unit) {
    const Kind kind = zoneSlots[source].kind;
    const DWORD id = unit->dwUnitId, klass = unit->dwTxtFileNo;
    if (source == 168 && klass >= 589 && klass <= 592) return Action::Remove;
    const auto& chests = runChestIds[source];
    const auto& shrines = runShrineIds[source];
    if (klass == 397 && (kind == Kind::Chest || kind == Kind::Shrine))
        return id && std::find(chests.begin(), chests.end(), id) != chests.end() ?
            Action::Remove : Action::Reject;
    if (kind == Kind::Shrine && (klass == kSanctuaryWellClass || klass == 2)) {
        const auto slot = std::find(shrines.begin(), shrines.end(), id);
        return id && slot != shrines.end() && (slot == shrines.begin()) == (klass == kSanctuaryWellClass) ?
            Action::Remove : Action::Reject;
    }
    // Portals and tracked event objects must already have been retired. A
    // restored lookalike with a new GUID is not authority to delete it.
    if (klass == 60 || (kind == Kind::Forge && klass == 193) ||
        (kind == Kind::Armory && IsArmoryRackClass(klass)) ||
        (kind == Kind::EvilUrns && klass == kEvilUrnClass) ||
        (kind == Kind::Imbue && klass == kImbueAltarClass) ||
        (kind == Kind::Malus && klass == kMalusClass)) return Action::Reject;
    return Action::Keep; // Unrelated scenery is part of the cached layout.
}

Action Classify(UnitAny* player, int source, Room1* room, UnitAny* unit) {
    if (unit == player || unit->dwType == UNIT_TILE) return Action::Keep;
    if (unit->dwType == UNIT_MONSTER && Companion(unit)) return Action::Keep;
    if (unit->dwType == UNIT_OBJECT) {
        const Action action = ObjectAction(source, unit);
        if (action != Action::Remove) return action;
        if (!Readable(unit->pObjectPath, sizeof(ObjectPath)) || unit->pObjectPath->pRoom1 != room ||
            !Readable(unit->pObjectData, sizeof(ObjectData)) ||
            !Readable(unit->pObjectData->pTxt, sizeof(ObjectTxt))) return Action::Reject;
    } else if (unit->dwType == UNIT_ITEM) {
        if (unit->dwMode != ITEM_MODE_ON_GROUND || !Readable(unit->pItemData, sizeof(ItemData)) ||
            unit->pItemData->pOwnerInventory || player->pInventory->pCursorItem == unit ||
            !Readable(unit->pItemPath, sizeof(ItemPath)) || D2COMMON_GetRoomFromUnit(unit) != room)
            return Action::Reject;
    } else if (unit->dwType == UNIT_MONSTER || unit->dwType == UNIT_MISSILE) {
        if (!Readable(unit->pPath, sizeof(Path)) || unit->pPath->pRoom1 != room) return Action::Reject;
        if (unit->dwType == UNIT_MONSTER) {
            if (!Readable(unit->pMonsterData, sizeof(MonsterData)) || !Readable(unit->pStats, sizeof(StatList)) ||
                !Readable(unit->pMonsterData->pMonStatsTxt, sizeof(MonStatsTxt))) return Action::Reject;
            const auto& row = *unit->pMonsterData->pMonStatsTxt;
            if (row.wId != unit->dwTxtFileNo) return Action::Reject;
            // Field merchants share native trade inventories. S14 AFB90 skips
            // inventory destruction for interactable NPCs; never walk their stock.
            const bool merchant = zoneSlots[source].kind == Kind::Merchant && row.dwFlags.bNPC &&
                row.dwFlags.bInteract && RoguelikeMarketVendor(unit->dwTxtFileNo);
            if (!merchant && (row.dwFlags.bNPC || row.dwFlags.binTown || row.dwFlags.bInteract ||
                D2COMMON_GetUnitStat(unit, STAT_ALIGNMENT, 0) != 0)) return Action::Reject;
        }
    } else return Action::Reject;
    if (unit->pInventory == player->pInventory || player->pPath->pTargetUnit == unit ||
        (unit->dwFlags2 & UNITFLAGEX_DEACTIVATED)) return Action::Reject;
    return Action::Remove;
}

struct Removal {
    UnitAny* unit;
    Room1* room;
    DWORD type, id, klass;
};

// Same E03A0 lookup as FindServerMonster, also for in-flight missiles. Test
// absence by type + GUID, not class (a replacement must not look absent).
UnitAny* Lookup(const BYTE* server, void* game, DWORD unitType, DWORD id) {
    const BYTE* entry = server + 0xE03A0;
    UnitAny* found = nullptr;
    __asm {
        mov ecx, game
        mov edx, id
        mov eax, unitType
        call entry
        mov found, eax
    }
    return found;
}

bool Collect(const Rooms& catalog, void* game, UnitAny* player, const BYTE* server,
    std::vector<Removal>* plan, std::string& error) {
    Room2* next = catalog.level->pRoom2First;
    unsigned visited = 0;
    for (size_t i = 0; i < catalog.count; ++i) {
        const Room& room = catalog.rooms[i];
        if (next != room.metadata || !room.Matches(catalog.level)) return false;
        Room1* active = next->pRoom1;
        next = next->pRoom2Next;
        if (!active && !room.restore) continue;
        if (!Readable(active, sizeof(Room1)) || active->pRoom2 != room.metadata) return false;
        for (UnitAny* u = active->pUnitFirst; u; u = u->pRoomNext) {
            if (++visited > 8192 || !Readable(u, sizeof(UnitAny))) return false;
            const Action action = Classify(player, catalog.source, active, u);
            if (action == Action::Keep) continue;
            if (action != Action::Remove || !plan || Lookup(server, game, u->dwType, u->dwUnitId) != u) {
                error = "uncertified retired unit type=" + std::to_string(u->dwType) +
                    " class=" + std::to_string(u->dwTxtFileNo) + " id=" + std::to_string(u->dwUnitId);
                return false;
            }
            plan->push_back({u, active, u->dwType, u->dwUnitId, u->dwTxtFileNo});
        }
    }
    return !next;
}

// The transfer can already have moved the hireling or summons to another
// room. Do not leave a path targeting a freed unit or retarget a companion.
bool ActiveRoomsSafe(const Rooms& catalog, const std::vector<Removal>& plan) {
    const auto end = catalog.rooms.begin() + catalog.count;
    const auto expected = std::count_if(catalog.rooms.begin(), end,
        [](const Room& r) { return r.metadata->pRoom1 != nullptr; });
    unsigned rooms = 0, units = 0;
    int found = 0;
    for (Room1* room = catalog.act->pRoom1; room; room = room->pRoomNext) {
        if (++rooms > 1024 || !Readable(room, sizeof(Room1)) ||
            !Readable(room->pRoom2, sizeof(Room2))) return false;
        // The Act's active chain and the Room2 catalog must agree in both
        // directions. An orphan could otherwise repopulate the slot later.
        if (room->pRoom2->pLevel == catalog.level) {
            if (room->pRoom2->pRoom1 != room ||
                std::none_of(catalog.rooms.begin(), end, [room](const Room& r) {
                    return r.metadata == room->pRoom2;
                })) return false;
            ++found;
        }
        if (plan.empty()) continue;
        for (UnitAny* u = room->pUnitFirst; u; u = u->pRoomNext) {
            if (++units > 8192 || !Readable(u, sizeof(UnitAny))) return false;
            if (u->dwType != UNIT_MONSTER || !Companion(u)) continue;
            if (!Readable(u->pPath, sizeof(Path))) return false;
            UnitAny* target = u->pPath->pTargetUnit;
            if (target && std::any_of(plan.begin(), plan.end(), [target](const Removal& entry) {
                return entry.unit == target;
            })) return false;
        }
    }
    return found == expected;
}

bool Remove(const BYTE* server, void* game, UnitAny* player, int source, const Removal& entry) {
    UnitAny* unit = Lookup(server, game, entry.type, entry.id);
    if (unit != entry.unit || !Readable(unit, sizeof(UnitAny)) || unit->dwType != entry.type ||
        unit->dwUnitId != entry.id || unit->dwTxtFileNo != entry.klass ||
        Classify(player, source, entry.room, unit) != Action::Remove) return false;
    if (entry.type == UNIT_ITEM) return RemoveRolledItem(game, player, unit);
    using RemoveUnit = void (__fastcall*)(void*, UnitAny*);
    reinterpret_cast<RemoveUnit>(const_cast<BYTE*>(server + 0xE20A0))(game, unit);
    if (Lookup(server, game, entry.type, entry.id)) return false;
    BYTE packet[6] = {0x0A, static_cast<BYTE>(entry.type)};
    memcpy(packet + 2, &entry.id, sizeof(entry.id));
    void* client = player->pPlayerData->pClient;
    const BYTE* sender = server + 0x8A3E0;
    __asm {
        push 6
        lea ecx, packet
        push ecx
        mov eax, client
        call sender
    }
    return true;
}
} // namespace ArenaRetirement

bool CleanRetiredArena(void* game, UnitAny* player, int source, std::string& error) {
    using namespace ArenaRetirement;
    if (!IsRunArenaLevel(source) || !zoneSlots[source].configured || zoneSlots[source].summitRoomLeaseCount ||
        !Readable(game, 0xEC) || game != zoneGame || game != runGame.load(std::memory_order_acquire) ||
        player != runPlayer || !Readable(player, sizeof(UnitAny)) || player->dwType != UNIT_PLAYER ||
        !Readable(player->pPath, sizeof(Path)) || !Readable(player->pInventory, sizeof(Inventory)) ||
        !Readable(player->pAct, sizeof(Act)) || player->dwAct >= 5 || player->pAct->dwAct != player->dwAct) {
        error = "retired arena server context changed";
        return false;
    }
    if (!ServerMonsters::PrepareRoomClear(error) || !SummitRoomDataBindings(error)) return false;
    const BYTE* server = RolledItemRemovalServer(game, player);
    // E0BF8 reads the active interaction byte before resolving the NPC/object.
    const BYTE interaction[] = {0x8A,0x4F,0x6C,0x84,0xC9,0x8B,0x57,0x64,0x8B,0x47,0x68};
    if (!server || !Readable(server + 0xE0BF8, sizeof(interaction)) ||
        memcmp(server + 0xE0BF8, interaction, sizeof(interaction)) ||
        reinterpret_cast<const BYTE*>(player)[0x6C]) {
        error = "retired arena removal unavailable or player still interacting";
        return false;
    }
    TargetStatus status;
    TargetUnused(player, source, &status); // Inspect the verified Act list, not destination freshness.
    if (!status.listVerified || !status.sourceFound || !status.generated || !status.target ||
        status.target->pMisc != player->pAct->pMisc || status.target->pMisc->pAct != player->pAct) {
        error = "retired arena level catalog unavailable";
        return false;
    }
    Rooms catalog{player->pAct, status.target, source};
    if (!catalog.Catalog() || !catalog.CheckStored(game, true)) {
        error = "retired arena room catalog invalid";
        return false;
    }
    std::vector<Removal> plan;
    bool clean = catalog.Restore(game, error);
    if (!clean && error.empty()) error = "retired room restoration incomplete";
    if (clean) {
        clean = Collect(catalog, game, player, server, &plan, error);
        if (!clean && error.empty()) error = "retired room census changed";
    }
    if (clean && !ActiveRoomsSafe(catalog, plan)) {
        error = "retired room references still active";
        clean = false;
    }
    if (clean) {
        for (const auto& entry : plan) {
            if (!Remove(server, game, player, source, entry)) {
                error = "retired arena unit removal unconfirmed";
                clean = false;
                break;
            }
        }
    }
    if (clean) clean = Collect(catalog, game, player, server, nullptr, error);
    if (clean && UberArena(source)) {
        auto& pending = zoneSlots[source].retiredPresetRooms;
        for (size_t i = 0; i < catalog.count; ++i) {
            Room2* room = catalog.rooms[i].metadata;
            if (!room->pRoom1 || std::find(pending.begin(), pending.end(), room) != pending.end()) continue;
            for (auto* p = room->pPreset; p; p = p->pPresetNext) {
                if (p->dwType == UNIT_MONSTER || (source == 168 && p->dwType == UNIT_OBJECT &&
                    p->dwTxtFileNo >= 589 && p->dwTxtFileNo <= 592)) {
                    pending.push_back(room);
                    break;
                }
            }
        }
    }
    if (!catalog.Release()) {
        error = "retired arena room lease release unconfirmed";
        return false;
    }
    if (clean && catalog.CheckStored(game, false)) return true;
    if (error.empty()) error = "retired arena still has stored units";
    return false;
}
