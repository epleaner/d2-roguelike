// Included after RoguelikeArmoryLoot.inc. All item operations run synchronously on the
// authoritative game thread. The panel holds a reference, never the physical item.
bool OwnedRunItemLocation(UnitAny* player, UnitAny* item, bool allowBelt);

UnitAny** ImbueBackpackCell(Inventory* inventory, int x, int y) {
    constexpr unsigned page = 2 + STORAGE_INVENTORY;
    if (!inventory || inventory->dwStoresCount <= page || inventory->dwStoresCount > 32 ||
        !Readable(inventory->pStores, sizeof(InventoryStore) * inventory->dwStoresCount)) return nullptr;
    const auto& store = inventory->pStores[page];
    if (unsigned(x) >= store.Width || unsigned(y) >= store.Height || store.Width > 32 || store.Height > 32)
        return nullptr;
    auto** cells = reinterpret_cast<UnitAny**>(store.pArray);
    return Readable(cells, sizeof(*cells) * store.Width * store.Height) ? cells + y * store.Width + x : nullptr;
}

bool ImbueSocketsEmpty(UnitAny* item) {
    Inventory* sockets = item->pInventory;
    return !sockets || (Readable(sockets, sizeof(*sockets)) && sockets->dwSignature == 0x01020304 &&
        sockets->pOwner == item && !sockets->dwItemCount && !sockets->pCursorItem &&
        !sockets->pFirstItem && !sockets->pLastItem && !D2COMMON_GetItemFromInventory(sockets));
}

UnitAny* ImbueBackpackInput(void* game, UnitAny* player, DWORD id, int x, int y) {
    Inventory* inventory = player->pInventory;
    if (!Readable(inventory, sizeof(*inventory)) || inventory->dwSignature != 0x01020304 ||
        inventory->pOwner != player || inventory->pCursorItem || !inventory->dwItemCount) return nullptr;
    UnitAny** cell = ImbueBackpackCell(inventory, x, y);
    UnitAny* item = FindRolledItem(game, id);
    if (!cell || !item || *cell != item || player->pPath->pTargetUnit == item ||
        !Readable(item->pItemData, sizeof(ItemData)) || !OwnedRunItemLocation(player, item, false) ||
        !Readable(item->pItemPath, sizeof(ItemPath)) || item->pItemPath->dwPosX != DWORD(x) ||
        item->pItemPath->dwPosY != DWORD(y)) return nullptr;
    return item;
}

bool ImbueEligible(UnitAny* item, const D2ItemDataTbl& bases, const sgptDataTable& records,
    std::string& error) {
    if (item->dwTxtFileNo >= DWORD(bases.nItemsTxtRecordCount) ||
        !RewardQualityAllowed(&bases, &records, item->dwTxtFileNo, 6)) {
        error = "That base cannot roll rare equipment."; return false;
    }
    const ItemsTxt& base = bases.pItemsTxt[item->dwTxtFileNo];
    // Body is the actual equippable type bit: includes rings, amulets and quivers,
    // not jewels, maps, charms, or incidental rare-capable misc rows.
    if (!records.pItemsTypeTxt[base.nType].nBody || base.bquest || base.bunique ||
        !item->pItemData->dwItemLevel || item->pItemData->dwItemLevel > 127) {
        error = "Choose non-quest, rare-capable equipment."; return false;
    }
    if (item->pItemData->dwFlags & ITEM_RUNEWORD) { error = "Runewords cannot be imbued."; return false; }
    if (!ImbueSocketsEmpty(item)) { error = "Remove socket contents before imbuing."; return false; }
    return true;
}

bool ImbueStatView(UnitAny* item, const Stat*& data, unsigned& count) {
    const StatList* list = D2COMMON_GetItemPropertyList(item, 0, 0x40);
    if (list && !Readable(list, 0x2C)) return false;
    count = list ? list->wStatCount1 : 0;
    data = count ? list->pStat : nullptr;
    return count <= 256 && (!count || Readable(data, sizeof(Stat) * count));
}

bool ImbueApplyTierThree(void* game, UnitAny* item, DWORD seed, WssCorruptionSelection& selected,
    std::string& error) {
    if (!WssSelectCorruption(item, seed, selected, error, 0, true)) return false;
    const DWORD pool = *reinterpret_cast<const DWORD*>(static_cast<const BYTE*>(game) + 0x70);
    if (!pool || D2COMMON_GetUnitStat(item, STAT_CORRUPTED, 0) ||
        D2COMMON_GetUnitStat(item, STAT_CORRUPTOR, 0)) {
        error = "The clean item could not be corrupted."; return false;
    }
    // Prove each effect landed independently; seeing only a valid marker is insufficient.
    Stat before[256];
    for (unsigned i = 0; i < selected.output.propertyCount; ++i) {
        auto& prop = selected.output.properties[i];
        if (prop.marker || prop.corruptor) { wssBindings.apply(item, &prop.native, pool); continue; }
        const Stat* data = nullptr;
        unsigned oldCount = 0, count = 0;
        if (prop.minimum <= 0 || !ImbueStatView(item, data, oldCount)) {
            error = "Unrecognized beneficial corruption property."; return false;
        }
        if (oldCount) memcpy(before, data, oldCount * sizeof(Stat));
        wssBindings.apply(item, &prop.native, pool);
        if (!ImbueStatView(item, data, count) ||
            (count == oldCount && (!count || !memcmp(before, data, count * sizeof(Stat))))) {
            error = "The corruption effect could not be confirmed."; return false;
        }
    }
    if (D2COMMON_GetUnitStat(item, STAT_CORRUPTED, 0) != selected.output.marker ||
        D2COMMON_GetUnitStat(item, STAT_CORRUPTOR, 0) != selected.output.corruptor) {
        error = "The item did not retain its corruption."; return false;
    }
    return true;
}

// Own the newly created unit until the original is positively debited. This also
// rolls it back if construction of the transaction receipt throws before commit.
struct ImbueStagedItem {
    void* game;
    UnitAny* player;
    UnitAny* item;
    json& result;
    std::string& error;
    ~ImbueStagedItem() {
        if (item && !RemoveRolledItem(game, player, item)) {
            result["commit_uncertain"] = true;
            error = "Imbue payout rollback unconfirmed; the altar is locked.";
        }
    }
};

bool ImbueCleanShell(void* game, UnitAny* item, const Drop& drop, bool ethereal, bool magicOnly) {
    if (!ArmoryGroundBaseMatches(game, item, drop, drop.baseId, drop.level, 2) &&
        !(magicOnly && ArmoryGroundBaseMatches(game, item, drop, drop.baseId, drop.level, 9))) return false;
    const ItemData& data = *item->pItemData;
    if (((data.dwFlags & ITEM_ETHEREAL) != 0) != ethereal) return false;
    for (unsigned i = 0; i < 3; ++i) if (data.wPrefix[i] || data.wSuffix[i]) return false;
    if (magicOnly) {
        // S14 rings/amulets have no automod: accept neither an affix ID nor a
        // hidden property list from some other constructor implementation.
        const Stat* stats = nullptr;
        unsigned count = 0;
        if (!ImbueStatView(item, stats, count) || count) return false;
    }
    return true;
}

bool ImbueAltarItem(void* game, UnitAny* player, UnitAny* altar, DWORD itemId, int x, int y,
    int absoluteDepth, std::minstd_rand& random, json& result, std::string& error) {
    if (!game || !player || player != runPlayer || runGame.load(std::memory_order_acquire) != game ||
        !runError.empty() || !ObservationTelemetry::MatchesContext(runEpoch, game, player) ||
        !Readable(player->pPath, sizeof(Path)) ||
        !altar || !Readable(altar->pObjectPath, sizeof(ObjectPath)) ||
        !Readable(altar->pObjectPath->pRoom1, sizeof(Room1))) {
        error = "The altar is no longer available."; return false;
    }
    UnitAny* input = ImbueBackpackInput(game, player, itemId, x, y);
    if (!input) { error = "Select the item in your backpack again."; return false; }
    D2ItemDataTbl* bases = nullptr;
    sgptDataTable* records = nullptr;
    ArmoryRoller roller{};
    const Create create = originalNaturalDrop ? originalNaturalDrop : createItem;
    const BYTE* server = RolledItemRemovalServer(game, player);
    if (!LabProfile::VerifyServer(error) || !PrepareWssBindings(error)) return false;
    if (!create || !server || !RewardTables(bases, records) || !ArmoryRollerReady(roller, records)) {
        error = "The native item tables are unavailable."; return false;
    }
    if (!ImbueEligible(input, *bases, *records, error)) return false;
    const int baseId = int(input->dwTxtFileNo), level = int(input->pItemData->dwItemLevel);
    const bool ethereal = (input->pItemData->dwFlags & ITEM_ETHEREAL) != 0;
    const bool magicOnly = records->pItemsTypeTxt[bases->pItemsTxt[baseId].nType].nMagic != 0;
    Drop drop{};
    drop.room = altar->pObjectPath->pRoom1;
    if (!ArmoryGroundTile(*altar->pObjectPath, drop.x, drop.y)) {
        error = "No safe space beside the altar."; return false;
    }
    drop.unit = player; drop.game = game; drop.baseId = baseId; drop.level = level;
    // A normal ring/amulet is promoted to MAGIC (+10AE5), preloading unwanted
    // affixes. S14's tempered branch (+10E78) only rolls two display names or
    // falls back to clean normal; ArmoryMakeRare overwrites both names.
    drop.quality = magicOnly ? 9 : 2;
    drop.spawnType = ITEM_MODE_ON_GROUND; drop.initFlags = 1;
    drop.format = *reinterpret_cast<const WORD*>(static_cast<const BYTE*>(game) + 0x78);
    if (!drop.format) { error = "Unsupported item format."; return false; }
    constexpr DWORD alwaysEthereal = 0x04;
    drop.generationFlags = RoguelikeLoot::kDropFlagNoSockets |
        (ethereal ? alwaysEthereal : RoguelikeLoot::kDropFlagNeverEthereal);
    drop.seed = drop.itemSeed = random();
    UnitAny* item = create(game, &drop, 1);
    if (!item) { error = "The altar could not create a clean base."; return false; }
    ImbueStagedItem staged{game, player, item, result, error};
    if (!ImbueCleanShell(game, item, drop, ethereal, magicOnly) ||
        !ArmoryMakeRare(roller, item, &result, absoluteDepth, random, false)) {
        error = "The rare affixes could not be confirmed."; return false;
    }
    WssCorruptionSelection selected{};
    if (!ImbueApplyTierThree(game, item, random(), selected, error)) return false;
    D2COMMON_SetItemFlag(item, 0x2000, FALSE);
    D2COMMON_SetItemFlag(item, ITEM_IDENTIFIED, TRUE);
    if (!ArmoryGroundBaseMatches(game, item, drop, baseId, level, 6) ||
        !(item->pItemData->dwFlags & ITEM_IDENTIFIED) || (item->pItemData->dwFlags & 0x2000) ||
        (((item->pItemData->dwFlags & ITEM_ETHEREAL) != 0) != ethereal) ||
        ImbueBackpackInput(game, player, itemId, x, y) != input || !ImbueSocketsEmpty(input)) {
        error = "Input or staged rare changed; imbue cancelled."; return false;
    }
    result["input_item_id"] = itemId; result["item_id"] = item->dwUnitId;
    result["base_id"] = baseId; result["item_level"] = level; result["quality"] = 6;
    result["ethereal"] = ethereal; result["position"] = {{"x", drop.x}, {"y", drop.y}};
    result["corruption"] = WssCorruptionJson(selected);
    result["corruption"]["tier"] = 3;
    result["commit_uncertain"] = false;
    // Same preflighted binding as ConsumeRunItem. D2Game+D39B0 unconditionally
    // sends the inventory update and calls D2D90 to unlink and destroy the unit;
    // unlike a 'use item' packet it does not dispatch a spell or decrement a stack.
    const DWORD oldCount = player->pInventory->dwItemCount;
    const BYTE* consume = server + 0xD39B0;
    __asm {
        push game
        mov ecx, player
        mov eax, input
        call consume
    }
    UnitAny* remaining = FindRolledItem(game, itemId);
    UnitAny** cell = ImbueBackpackCell(player->pInventory, x, y);
    if (!remaining && cell && !*cell && player->pInventory->dwItemCount == oldCount - 1) {
        staged.item = nullptr; return true;
    }
    if (remaining == input && ImbueBackpackInput(game, player, itemId, x, y) == input &&
        player->pInventory->dwItemCount == oldCount) {
        error = "The original was not consumed; imbue cancelled."; return false;
    }
    // Never delete the verified replacement if the original might already be gone.
    staged.item = nullptr;
    result["commit_uncertain"] = true;
    error = "Imbue debit unconfirmed; the altar is locked. Check beside the altar.";
    return false;
}
