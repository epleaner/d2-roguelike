// S14 Patch 2: the stock ticket dispatcher publishes the event after transfer.
// The game owns one event slot, not one per arena.
void SetUberEvent(void* game, int level, int tier) {
    auto* memory = static_cast<BYTE*>(game);
    auto& owner = *reinterpret_cast<DWORD*>(memory + 0x1df4);
    auto& flags = *reinterpret_cast<DWORD*>(memory + 0x2628);
    if (!level) {
        if (owner >= 40 && owner <= 45) owner = flags = 0;
        return;
    }
    // Necropolis Void is reached after the jungle and swamp gates (stage 4).
    flags = (tier << 8) | (level == 168 || level == 185 || level < 137 ? 0 : 1);
    if (level == 163) flags |= 4u << 16;
    owner = level == 185 ? 41 : level == 137 ? 42 : level == 163 ? 43 :
        level == 168 ? 44 : level == 188 ? 45 : 40;
}

// A retired Room2 retains its DS1 but the engine will not instantiate its
// presets again. Invoke the same server preset handler, never a generic spawn.
void ReplayS14Preset(void* game, Room1* room, PresetUnit* preset, BYTE* entry) {
    __asm {
        push ebx
        push esi
        push edi
        mov ebx, game
        mov esi, preset
        mov edi, room
        call entry
        pop edi
        pop esi
        pop ebx
    }
}
void ReplayUberRooms(void* game, ZoneSlot& zone) {
    auto& pending = zone.retiredPresetRooms;
    auto* server = reinterpret_cast<BYTE*>(GetModuleHandleA("D2Game.dll"));
    for (size_t i = pending.size(); i-- > 0;) {
        Room2* room = pending[i];
        if (!room->pRoom1) continue;
        pending.erase(pending.begin() + i);
        for (auto* p = room->pPreset; p; p = p->pPresetNext) {
            if (p->dwType == UNIT_MONSTER || (zone.selectedClassId == 989 && p->dwType == UNIT_OBJECT &&
                p->dwTxtFileNo >= 589 && p->dwTxtFileNo <= 592))
                ReplayS14Preset(game, room->pRoom1, p, server + 0xe13b0);
        }
    }
}
void StartUberArena(void* game, UnitAny* player, int level, ZoneSlot& zone) {
    auto& ledger = runBossDefeats[level];
    ledger.expected = level == 185 ? 3 : level == 163 ? 2 : 1;
    SetUberEvent(game, level, zone.uberTier);
    if (zone.replayUberPresets) ReplayUberRooms(game, zone);
    if (level == 163 || (level <= 135 && zone.replayUberPresets)) {
        // Stock room callback: activate the final gate or roll the mini in
        // previously initialized rooms that won't call the dispatcher again.
        auto* mod = reinterpret_cast<BYTE*>(GetModuleHandleA("ProjectDiablo.dll"));
        using Populate = void (__stdcall*)(void*, Room1*);
        auto populate = reinterpret_cast<Populate>(mod + 0x36ff60);
        Level* map = player->pPath->pRoom1->pRoom2->pLevel;
        for (auto* room = map->pRoom2First; room; room = room->pRoom2Next) {
            if (!room->pRoom1) continue;
            populate(game, room->pRoom1);
            if (level == 163) break;
        }
    }
}

bool RegisterUberDeath(int level, UnitAny* unit) {
    const int root = zoneSlots[level].selectedClassId;
    if (RoguelikeUber::Classify(unit->dwTxtFileNo) != RoguelikeUber::Classify(root)) return false;
    auto& ledger = runBossDefeats[level];
    if (!ledger.Contains(unit->dwUnitId) && !ledger.Append(unit->dwUnitId)) return false;
    if (level == 168) {
        // The altar latches the selected statues (bits 1–3). Never certify
        // the first kill while another selected Ancient is still outstanding.
        const DWORD flags = *reinterpret_cast<const DWORD*>(
            static_cast<const BYTE*>(zoneGame) + 0x2628);
        ledger.expected = ((flags >> 1) & 1u) + ((flags >> 2) & 1u) + ((flags >> 3) & 1u);
    }
    if (unit->dwTxtFileNo == root || !runBossUnit[level]) runBossUnit[level] = unit->dwUnitId;
    return true;
}
