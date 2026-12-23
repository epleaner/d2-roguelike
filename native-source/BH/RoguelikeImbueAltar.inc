// S14 Patch #2 Objects.txt 201 (mx): the shrine's white core disappears in opened mode.
constexpr int kImbueOperate = 2;
ContainerOperate stockAltarOperate = nullptr;
DWORD lastImbueVisitToken = 0; // Server thread, process lifetime; never reuse a live or stale token.

json CreateImbueEvent(void* game, UnitAny* player, int level, ZoneSlot& zone,
    const RunLayout& layout) {
    if (lastImbueVisitToken == UINT32_MAX) return Failure("Imbue visit identity exhausted");
    json event = CreateSummitContainers(game, player, level, layout, zone.imbueAltarIds,
        [&](unsigned) { return SummitContainerSpec{kImbueAltarClass, kImbueOperate, zone.imbueSpent}; },
        "imbue_altar_spawned", "altars");
    if (!event.value("ok", false)) return event;
    zone.imbueVisitToken = ++lastImbueVisitToken;
    ChoiceName name{};
    name.playerId = player->dwUnitId;
    name.source = level;
    name.epoch = runEpoch;
    wcscpy_s(name.text, L"Imbue Altar");
    std::lock_guard<std::mutex> lock(mutex);
    choiceNames[zone.imbueAltarIds[0]] = std::move(name);
    return event;
}

bool AvailableImbueAltar(ContainerOperation* op, const RunOwnedObject& owner) {
    if (!ActiveContainer(op, owner, Pending::ZoneKind::Imbue)) return false;
    const ZoneSlot& zone = zoneSlots[owner.area];
    return op->player->dwMode != PLAYER_MODE_DEATH && op->player->dwMode != PLAYER_MODE_DEAD &&
        !zone.imbueSpent && zone.imbueAltarIds[0] == owner.unitId &&
        zone.imbueVisitToken && op->object->dwMode == 0;
}

int __fastcall OperateImbueAltar(ContainerOperation* op, int operation) {
    if (!op || !op->object || op->game != zoneGame || op->object->dwTxtFileNo != kImbueAltarClass)
        return stockAltarOperate(op, operation);
    const RunOwnedObject* owner = OwnedContainer(op);
    if (!owner) return stockAltarOperate(op, operation); // Natural shrines retain their original effect.
    if (operation != kImbueOperate || !AvailableImbueAltar(op, *owner)) return 0;
    RoguelikeImbuePanel::Open(owner->playerId, owner->unitId, zoneSlots[owner->area].imbueVisitToken);
    return 1;
}

bool AttachImbueAltarOperator(BYTE* server) {
    // Pinned D2Game SHA-256 24b293b8…ef14f53. Same dispatcher/ABI as Summit racks.
    auto* slot = reinterpret_cast<ContainerOperate*>(server + 0x107BB8) + kImbueOperate;
    const BYTE prefix[] = {0x83,0xec,0x14,0x56,0x8b,0xf1,0x8b,0x4e,0x08,0x57};
    const BYTE* shrine = server + 0x6DA00;
    if (!Readable(slot, sizeof(*slot)) || *slot != reinterpret_cast<ContainerOperate>(server + 0x6DA00) ||
        !Readable(shrine, sizeof(prefix)) || memcmp(shrine, prefix, sizeof(prefix)))
        return false;
    stockAltarOperate = *slot;
    return DetourAttach(reinterpret_cast<void**>(&stockAltarOperate),
        reinterpret_cast<void*>(OperateImbueAltar)) == NO_ERROR;
}

bool ParseImbueSubmission(std::string_view text, std::array<DWORD, 5>& fields) {
    if (text.empty()) return false;
    const char* cursor = text.data();
    const char* end = cursor + text.size();
    for (size_t i = 0; i < fields.size(); ++i) {
        if (i && (cursor == end || *cursor++ != ' ')) return false;
        const auto parsed = std::from_chars(cursor, end, fields[i]);
        if (parsed.ec != std::errc{}) return false;
        cursor = parsed.ptr;
    }
    return cursor == end && fields[0] && fields[1] && fields[2] != UINT32_MAX &&
        fields[3] <= INT_MAX && fields[4] <= INT_MAX;
}

void SubmitImbueAltar(void* game, UnitAny* player, std::string_view arguments) {
    std::array<DWORD, 5> fields{};
    if (!ParseImbueSubmission(arguments, fields) || !player || player != runPlayer || game != zoneGame ||
        game != runGame.load(std::memory_order_acquire)) return;
    const auto [token, altarId, itemId, x, y] = fields;
    if (!RoguelikeImbuePanel::ConsumeSubmission(token, altarId, itemId, x, y)) return;
    const int level = runStage.load(std::memory_order_acquire);
    if (level < 13 || level > 254 || zoneSlots[level].imbueVisitToken != token ||
        zoneSlots[level].imbueAltarIds[0] != altarId) {
        RoguelikeImbuePanel::Result(token, false, "This altar visit has ended.");
        return;
    }
    UnitAny* altar = FindServerObject(game, altarId, kImbueAltarClass);
    ContainerOperation op{game, altar, player};
    const RunOwnedObject* owner = altar ? OwnedContainer(&op) : nullptr;
    if (!owner || !AvailableImbueAltar(&op, *owner)) {
        RoguelikeImbuePanel::Result(token, false, "This altar is spent or out of reach.");
        return;
    }
    ZoneSlot& zone = zoneSlots[level];
    std::minstd_rand random(GetTickCount() ^ token ^ itemId ^ altarId);
    std::string error;
    json result;
    zone.imbueSpent = true; // Claim before entering native inventory operations.
    if (!ImbueAltarItem(game, player, altar, itemId, static_cast<int>(x), static_cast<int>(y),
            zone.absoluteDepth, random, result, error)) {
        zone.imbueSpent = !runError.empty() || (result.is_object() && result.value("commit_uncertain", false));
        if (zone.imbueSpent) {
            zone.imbueResult = std::move(result);
            SetContainerSpent(altar); // Never replay an unconfirmed native debit, even after resume.
        }
        RoguelikeImbuePanel::Result(token, false, error.c_str());
        return;
    }
    zone.imbueResult = std::move(result);
    SetContainerSpent(altar);
    RoguelikeImbuePanel::Result(token, true, "Your imbued item is beside the altar.");
}
