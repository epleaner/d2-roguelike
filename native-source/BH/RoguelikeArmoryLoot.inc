// Included inside ServerSpawns.cpp's anonymous namespace, on the server game thread.
using ArmoryRareName = WORD (__stdcall*)(UnitAny*, int);

struct ArmoryRoller {
    ArmoryRareName name;
    ApplyAffixRow apply;
    const D2MagicAffixDataTbl* affixes;
    const sgptDataTable* records;
};

bool ArmoryRollerReady(ArmoryRoller& roller, const sgptDataTable* records) {
    const BYTE* server = reinterpret_cast<const BYTE*>(GetModuleHandleA("D2Game.dll"));
    const auto apply = NativeAffixDispatcher();
    if (!server || !apply || !rollAffix || !WssPropertiesTableValid(records)) return false;
    // S14 rare constructor +1525F calls +14210(item, prefix); +1546E calls
    // D2Common.#10996(AFFIX, nullptr, item, row, 0, 0), not the cube property wrapper.
    constexpr BYTE nameSignature[] = {0xb8,0x04,0x10,0,0,0xe8,0x06,0x26,0xff,0xff};
    const BYTE* name = server + 0x14210;
    if (!Readable(name, sizeof(nameSignature)) || memcmp(name, nameSignature, sizeof(nameSignature))) return false;
    const auto* table = D2COMMON_10492_DATATBLS_GetMagicAffixDataTables();
    if (!Readable(table, sizeof(*table)) || table->nMagicAffixTxtRecordCount <= 0 ||
        table->nMagicAffixTxtRecordCount > 32767 || !Readable(table->pMagicAffixTxt,
            size_t(table->nMagicAffixTxtRecordCount) * sizeof(AutoMagicTxt)) ||
        table->pMagicSuffix != table->pMagicAffixTxt || table->pMagicPrefix <= table->pMagicSuffix ||
        table->pAutoMagic <= table->pMagicPrefix ||
        table->pAutoMagic > table->pMagicAffixTxt + table->nMagicAffixTxtRecordCount) return false;
    roller = {reinterpret_cast<ArmoryRareName>(const_cast<BYTE*>(name)),
        apply, table, records};
    return true;
}

int ArmoryChooseBase(const D2ItemDataTbl& bases, const sgptDataTable& records,
    bool weapon, int level, int characterLevel, int depth, DWORD playerClass,
    bool firstRare, std::minstd_rand& random) {
    const int first = weapon ? 0 : bases.nWeaponsTxtRecordCount;
    const int end = weapon ? bases.nWeaponsTxtRecordCount : first + bases.nArmorTxtRecordCount;
    int selected = -1, seen = 0;
    bool foundClass = false;
    for (int i = first; i < end; ++i) {
        const auto& base = bases.pItemsTxt[i];
        if (depth >= 50 && base.dwcode != base.dwultracode &&
            (depth >= 90 || base.dwcode != base.dwubercode)) continue;
        if (!RewardQualityAllowed(&bases, &records, i, 6)) continue;
        const auto required = records.pItemsTypeTxt[base.nType].nClass;
        const bool matching = required == playerClass;
        if (!matching && (required != 0xff || foundClass)) continue;
        if (!RewardBaseRowEligible(base, level, characterLevel, false,
                RoguelikeLoot::BaseKind::Equipment, matching)) continue;
        // Roll once on the first eligible match. On a miss keep the ordinary
        // reservoir, including both universal and matching bases.
        if (firstRare && matching) {
            firstRare = false;
            foundClass = std::uniform_int_distribution<int>(1, 4)(random) <= 3;
            if (foundClass) seen = 0;
        }
        if (std::uniform_int_distribution<int>(1, ++seen)(random) == 1) selected = i;
    }
    return selected;
}

bool ArmoryGroundTile(const ObjectPath& anchor, int& x, int& y) {
    const CollMap* map = anchor.pRoom1->Coll;
    if (!Readable(map, sizeof(*map))) return false;
    const uint64_t cells = uint64_t(map->dwSizeGameX) * map->dwSizeGameY;
    if (!cells || cells > 65536 || !Readable(map->pMapStart, size_t(cells) * sizeof(WORD))) return false;
    // Same loaded server room; include ground-item, object and no-drop collision.
    for (int radius = 1; radius <= 6; ++radius) {
        for (int dy = -radius; dy <= radius; ++dy) for (int dx = -radius; dx <= radius; ++dx) {
            if (std::abs(dx) != radius && std::abs(dy) != radius) continue;
            const int px = int(anchor.dwPosX) + dx, py = int(anchor.dwPosY) + dy;
            const unsigned mx = unsigned(px) - map->dwPosGameX, my = unsigned(py) - map->dwPosGameY;
            if (mx < map->dwSizeGameX && my < map->dwSizeGameY &&
                !(map->pMapStart[size_t(my) * map->dwSizeGameX + mx] & 0x3E01)) {
                x = px; y = py; return true;
            }
        }
    }
    return false;
}

bool ArmoryFillCharges(UnitAny* item, DWORD skill) {
    StatList* list = D2COMMON_GetItemPropertyList(item, 0, 0x40);
    if (!Readable(list, 0x2C) || list->wStatCount1 > 256 ||
        !Readable(list->pStat, list->wStatCount1 * sizeof(Stat))) return false;
    for (unsigned i = 0; i < list->wStatCount1; ++i) {
        const Stat& stat = list->pStat[i];
        if (stat.wStatIndex != STAT_CHARGED || DWORD(stat.wSubIndex >> 6) != skill) continue;
        const WORD layer = stat.wSubIndex;
        const unsigned maximum = (stat.dwStatValue >> 8) & 0xff;
        if (!maximum) return false;
        const unsigned full = maximum * 0x101;
        D2COMMON_SetPropertyStat(list, STAT_CHARGED, full, layer);
        return D2COMMON_GetUnitStat(item, STAT_CHARGED, layer) == full;
    }
    return false;
}

// Values here are the live packed stat list (not recalculated tooltip values).
bool ArmoryReadStats(UnitAny* item, json& snapshot) {
    snapshot = json::array();
    StatList* list = D2COMMON_GetItemPropertyList(item, 0, 0x40);
    if (!list) return true;
    if (!Readable(list, 0x2C) || list->wStatCount1 > 256 ||
        (list->wStatCount1 && !Readable(list->pStat, list->wStatCount1 * sizeof(Stat)))) return false;
    for (unsigned i = 0; i < list->wStatCount1; ++i) {
        const Stat& stat = list->pStat[i];
        snapshot.push_back({{"stat_id", stat.wStatIndex}, {"layer", stat.wSubIndex},
            {"raw", static_cast<int32_t>(stat.dwStatValue)}});
    }
    return true;
}

bool ArmoryApplyPerfectRow(const ArmoryRoller& roller, UnitAny* item, const AutoMagicTxt& source, json* evidence) {
    AutoMagicTxt row = source; // Native dispatch consumes this local row synchronously.
    for (auto& mod : row.hMods) {
        if (mod.dwProp == DWORD(-1)) break;
        if (mod.dwProp >= roller.records->dwProportiesRecs) return false;
        const unsigned fn = roller.records->pPropertiesTxt[mod.dwProp].nFunc[0];
        // Proc chance/skill level, elemental damage endpoints, and charge
        // count/skill level are independent inputs, NOT random min/max ranges.
        const bool independent = fn == 11 || fn == 15 || fn == 19;
        const int minimum = mod.dwMin, maximum = mod.dwMax;
        if (!independent) mod.dwMin = mod.dwMax = (std::max)(minimum, maximum);
        if (evidence) (*evidence)["properties"].push_back({
            {"property_id", mod.dwProp}, {"parameter", mod.dwPar}, {"function", fn},
            {"row_min", minimum}, {"row_max", maximum}, {"applied_min", mod.dwMin},
            {"applied_max", mod.dwMax}, {"independent_inputs", independent}});
    }
    roller.apply(0, nullptr, item, &row, 0, 0);
    for (const auto& mod : row.hMods) {
        if (mod.dwProp == DWORD(-1)) break;
        if (roller.records->pPropertiesTxt[mod.dwProp].nFunc[0] == 19 &&
            !ArmoryFillCharges(item, mod.dwPar)) return false;
    }
    if (evidence) {
        (*evidence)["sockets_after"] = D2COMMON_GetUnitStat(item, STAT_SOCKETS, 0);
        if (!ArmoryReadStats(item, (*evidence)["stats_after"])) return false;
    }
    return true;
}

// Only accept a native legal roll. Rank by affix level within its rare
// prefix/suffix group, excluding single-tier groups from the guarantee.
bool ArmoryTopTier(const D2MagicAffixDataTbl& table, const AutoMagicTxt& row, bool prefix) {
    bool lower = false;
    const auto* end = prefix ? table.pAutoMagic : table.pMagicPrefix;
    for (auto* other = prefix ? table.pMagicPrefix : table.pMagicSuffix; other < end; ++other) {
        if (other->dwGroup != row.dwGroup || !other->nRare || !other->wSpawnable ||
            !other->bFrequency || other->wVersion != row.wVersion) continue;
        if (other->dwLevel > row.dwLevel) return false;
        if (other->dwLevel < row.dwLevel) lower = true;
    }
    return lower;
}

bool ArmoryMakeRare(const ArmoryRoller& roller, UnitAny* item, json* receipt,
    int depth, std::minstd_rand& random, bool rack) {
    const unsigned upgradeChance = RoguelikeLoot::DepthReward(5000, depth, 15000) - 5000;
    ItemData& data = *item->pItemData;
    data.dwQuality = 6;
    data.wRarePrefix = roller.name(item, 1);
    data.wRareSuffix = roller.name(item, 0);
    if (!data.wRarePrefix || !data.wRareSuffix) return false;
    if (receipt && !ArmoryReadStats(item, (*receipt)["base_stats"])) return false;
    unsigned count = 0;
    for (bool prefix : {true, false}) {
        WORD* slots = prefix ? data.wPrefix : data.wSuffix;
        for (unsigned i = 0; i < 3; ++i) {
            // Require spawnable, force a roll, do NOT assign properties here.
            // The native roller sees the stored slots as it checks groups,
            // rare/level/class/type restrictions and row frequencies.
            // Reserve one slot on each side for a top tier. The native picker
            // enforces type, level and exclusion groups before any stats mutate.
            const bool top = rack && depth >= 110 && i == 0;
            unsigned id = 0;
            const AutoMagicTxt* row = nullptr;
            for (unsigned attempt = 0; attempt < 128; ++attempt) {
                id = rollAffix(item, 1, 1, 0, prefix, 0, 0);
                if (!id) break;
                if (id > unsigned(roller.affixes->nMagicAffixTxtRecordCount)) return false;
                row = roller.affixes->pMagicAffixTxt + id - 1;
                if (!top || ArmoryTopTier(*roller.affixes, *row, prefix)) break;
                row = nullptr;
            }
            if (!row) {
                if (rack && depth >= 70) return false;
                break;
            }
            // Compare two native legal candidates before committing any stats.
            // Never replace a guaranteed top tier or require new groups on an imbue.
            if (!top && upgradeChance && random() % 10000 < upgradeChance) {
                const unsigned other = rollAffix(item, 1, 1, 0, prefix, 0, 0);
                if (other > unsigned(roller.affixes->nMagicAffixTxtRecordCount)) return false;
                if (other && roller.affixes->pMagicAffixTxt[other - 1].dwLevel > row->dwLevel) {
                    id = other;
                    row = roller.affixes->pMagicAffixTxt + id - 1;
                }
            }
            if (!row->nRare || !row->wSpawnable || !row->bFrequency || row >= roller.affixes->pAutoMagic ||
                (row >= roller.affixes->pMagicPrefix) != prefix) return false;
            slots[i] = WORD(id);
            json* evidence = nullptr;
            if (receipt) {
                auto& selected = (*receipt)["affixes"];
                selected.push_back({{"id", id}, {"group", row->dwGroup}, {"prefix", prefix},
                    {"top_tier", ArmoryTopTier(*roller.affixes, *row, prefix)},
                    {"slot", i}, {"name", std::string(row->szName, strnlen(row->szName, sizeof(row->szName)))}});
                evidence = &selected.back();
            }
            if (!ArmoryApplyPerfectRow(roller, item, *row, evidence)) return false;
            ++count;
        }
    }
    return count != 0;
}

int ArmoryDropLevel(void* game, UnitAny* player, UnitAny* rack) {
    if (!game || !player || !rack || rack->dwType != UNIT_OBJECT || !runError.empty() ||
        !ObservationTelemetry::MatchesContext(runEpoch, game, player) ||
        !Readable(rack->pObjectPath, sizeof(ObjectPath))) return 0;
    Room1* room = rack->pObjectPath->pRoom1;
    if (!Readable(room, sizeof(*room)) || !Readable(room->pRoom2, sizeof(Room2)) ||
        !Readable(room->pRoom2->pLevel, sizeof(Level))) return 0;
    const DWORD area = room->pRoom2->pLevel->dwLevelNo;
    if (area >= zoneSlots.size() || zoneSlots[area].kind != Pending::ZoneKind::Armory) return 0;
    const ZoneSlot& zone = zoneSlots[area];
    return RoguelikeLoot::RewardItemLevel(zone.configuredRow.wMonLvl[0], zone.depth, zone.testOnly);
}

bool ArmoryGroundBaseMatches(void* game, UnitAny* item, const Drop& drop, int baseId, int level,
    DWORD expectedQuality = 2) {
    return Readable(item, sizeof(*item)) && item->dwType == UNIT_ITEM &&
        item->dwTxtFileNo == DWORD(baseId) && item->dwMode == ITEM_MODE_ON_GROUND &&
        Readable(item->pItemPath, sizeof(ItemPath)) && item->pItemPath->dwPosX == DWORD(drop.x) &&
        item->pItemPath->dwPosY == DWORD(drop.y) && D2COMMON_GetRoomFromUnit(item) == drop.room &&
        FindRolledItem(game, item->dwUnitId) == item && Readable(item->pItemData, sizeof(ItemData)) &&
        item->pItemData->dwItemLevel == DWORD(level) && item->pItemData->dwQuality == expectedQuality;
}

bool DropArmoryRackItem(void* game, UnitAny* player, UnitAny* rack, bool weapon,
    bool firstRare, int depth, std::minstd_rand& random, json* receipt) {
    const int level = ArmoryDropLevel(game, player, rack);
    if (!level) return false;
    const int characterLevel = MarketCharacterLevel();
    D2ItemDataTbl* bases = nullptr;
    sgptDataTable* records = nullptr;
    ArmoryRoller roller{};
    Drop drop{};
    if (!RewardLevelsValid(level, characterLevel) || !RewardTables(bases, records) ||
        !ArmoryRollerReady(roller, records) || !ArmoryGroundTile(*rack->pObjectPath, drop.x, drop.y)) return false;
    const int baseId = ArmoryChooseBase(*bases, *records, weapon, level, characterLevel,
        depth, player->dwTxtFileNo, firstRare, random);
    if (baseId < 0) return false;
    // Construct base, durability, automods and staffmods exactly once. Rolling
    // a stock rare first would require removing random affix stats intermingled
    // with the base's own properties (including layered class skills).
    drop.baseId = baseId; drop.unit = player; drop.game = game; drop.level = level; drop.room = rack->pObjectPath->pRoom1;
    drop.quality = 2; drop.spawnType = ITEM_MODE_ON_GROUND; drop.initFlags = 1;
    drop.format = *reinterpret_cast<const WORD*>(static_cast<const BYTE*>(game) + 0x78);
    drop.generationFlags = RoguelikeLoot::DropGenerationFlags(false);
    drop.seed = drop.itemSeed = random();
    const Create constructor = originalNaturalDrop ? originalNaturalDrop : createItem;
    if (!constructor || !drop.format) return false;
    UnitAny* item = constructor(game, &drop, 1);
    if (!item) return false;
    json audit;
    WssCorruptionSelection corruption{};
    std::string error;
    if (!ArmoryGroundBaseMatches(game, item, drop, baseId, level) ||
        !ArmoryMakeRare(roller, item, receipt ? &audit : nullptr, depth, random, true) ||
        item->pItemData->dwQuality != 6 ||
        (depth >= 130 && (!ApplyWssCorruption(game, item, random(), corruption, error) ||
            D2COMMON_GetUnitStat(item, STAT_CORRUPTED, 0) != corruption.output.marker ||
            D2COMMON_GetUnitStat(item, STAT_CORRUPTOR, 0) != corruption.output.corruptor))) {
        if (!RemoveRolledItem(game, player, item)) runError = "Armory rack item rollback could not be confirmed";
        return false;
    }
    D2COMMON_SetItemFlag(item, 0x2000, FALSE); // Not vendor stock.
    D2COMMON_SetItemFlag(item, ITEM_IDENTIFIED, TRUE);
    if (receipt) {
        if (depth >= 130) audit["corruption"] = WssCorruptionJson(corruption);
        audit["item_id"] = item->dwUnitId;
        audit["base_id"] = item->dwTxtFileNo;
        audit["code"] = Code(bases->pItemsTxt[baseId]);
        audit["category"] = weapon ? "weapon" : "armor";
        audit["quality"] = item->pItemData->dwQuality;
        audit["item_level"] = item->pItemData->dwItemLevel;
        audit["prefixes"] = item->pItemData->wPrefix;
        audit["suffixes"] = item->pItemData->wSuffix;
        audit["position"] = {{"x", drop.x}, {"y", drop.y}};
        *receipt = std::move(audit);
    }
    return true;
}
