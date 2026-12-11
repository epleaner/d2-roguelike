// S14 Patch #2 Objects.txt: evilurn, class 466, token 8c, InitFn 3, OperateFn 68.
constexpr int kEvilUrnOperate = 68;
constexpr unsigned kEvilUrnCount = 5;

bool PlanEvilUrnsLayout(Room1* current, UnitAny* player, int level, RunLayout& layout) {
    // D2 projects (dx,dy) to (16*(dx-dy),8*(dx+dy)). These integer
    // pentagons inscribe a roughly circular ring on screen, not in world XY.
    constexpr RunTile wide[] = {{-8,-8}, {1,-6}, {9,4}, {4,9}, {-6,1}};
    constexpr RunTile compactRing[] = {{-6,-6}, {1,-5}, {7,3}, {3,7}, {-5,1}};
    return PlanSummitContainers(current, player, level, layout, kEvilUrnCount,
        [&](unsigned i, int step) { return step == 4 ? wide[i] : compactRing[i]; });
}

bool SpawnEvilUrnPack(void* game, UnitAny* player, UnitAny* urn, int level, unsigned index);
ContainerOperate stockEvilUrn = nullptr;
// Native end-animation event: game/object in ECX/EDX; five callee-cleaned arguments.
using QueueUrnEvent = void (__fastcall*)(void*, UnitAny*, int, DWORD, int, int, int);
QueueUrnEvent queueUrnEvent = nullptr;

int __fastcall OperateEvilUrn(ContainerOperation* op, int operation) {
    if (!op || !op->object || op->game != zoneGame || op->object->dwTxtFileNo != kEvilUrnClass)
        return stockEvilUrn(op, operation);
    const RunOwnedObject* owner = OwnedContainer(op);
    if (!owner) return stockEvilUrn(op, operation); // Even a real, ordinary class-466 urn.
    if (operation != kEvilUrnOperate || op->object->dwMode != 0 ||
        !ActiveContainer(op, *owner, Pending::ZoneKind::EvilUrns)) return 0;
    const int level = static_cast<int>(owner->area);
    ZoneSlot& zone = zoneSlots[level];
    const auto found = std::find(zone.urnIds.begin(), zone.urnIds.end(), owner->unitId);
    if (found == zone.urnIds.end()) return 0;
    const unsigned index = static_cast<unsigned>(found - zone.urnIds.begin());
    if (zone.urnOpened[index]) return 0;
    zone.urnOpened[index] = true; // Claim before native calls; ignore repeat/reentrant opens.
    if (!SpawnEvilUrnPack(op->game, op->player, op->object, level, index)) {
        zone.urnOpened[index] = false; // No irreversible spawn occurred.
        return 0;
    }
    // Match stock's 7-frame operating animation, selectable bit, and ENDANIM
    // event. Do not call the stock operator: it independently rolls traps/loot/packs.
    containerChangeMode(op->object, 1);
    op->object->dwFlags &= ~UNITFLAG_SELECTABLE;
    const DWORD frame = *reinterpret_cast<const DWORD*>(static_cast<const BYTE*>(op->game) + 0xA8);
    queueUrnEvent(op->game, op->object, 1, frame + 7 + 1, 0, 0, 0);
    return 1;
}

bool AttachEvilUrnOperator(BYTE* server) {
    // SHA-256 24b293b8…ef14f53. Dispatcher RVA 0x6A400 calls table[EDX]
    // with ECX = {game, object, player, ...}. Slot 68 is RVA 0x6EDB0.
    // Its RVA 0x6EE37 schedules ENDANIM through RVA 0x8EA80 before stock spawns.
    auto* slot = reinterpret_cast<ContainerOperate*>(server + 0x107BB8) + kEvilUrnOperate;
    const BYTE handlerPrefix[] = {0x83,0xec,0x0c,0x56,0x8b,0xf1,0x8b,0x46,0x04};
    const BYTE eventPrefix[] = {0x53,0x8b,0x5c,0x24,0x08,0x83,0xfb,0x0f};
    if (!Readable(slot, sizeof(*slot)) || *slot != reinterpret_cast<ContainerOperate>(server + 0x6EDB0) ||
        !Readable(server + 0x6EDB0, sizeof(handlerPrefix)) ||
        memcmp(server + 0x6EDB0, handlerPrefix, sizeof(handlerPrefix)) ||
        !Readable(server + 0x8EA80, sizeof(eventPrefix)) ||
        memcmp(server + 0x8EA80, eventPrefix, sizeof(eventPrefix))) return false;
    queueUrnEvent = reinterpret_cast<QueueUrnEvent>(server + 0x8EA80);
    stockEvilUrn = *slot;
    return DetourAttach(reinterpret_cast<void**>(&stockEvilUrn),
        reinterpret_cast<void*>(OperateEvilUrn)) == NO_ERROR;
}

json CreateEvilUrnsEvent(void* game, UnitAny* player, int level, ZoneSlot& zone,
    const RunLayout& layout) {
    return CreateSummitContainers(game, player, level, layout, zone.urnIds,
        [&](unsigned i) { return SummitContainerSpec{kEvilUrnClass, kEvilUrnOperate,
            zone.urnOpened[i] != 0}; }, "evil_urns_spawned", "urns");
}
