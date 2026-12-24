// ServerSpawns.cpp anonymous namespace. DropRunMisc validates all four code
// bytes, quality and placement; native spawnstack is not a quantity contract.
json DropRunStack(void* game, UnitAny* player, UnitAny* dropper, int itemLevel,
    DWORD seed, const char* code, int quantity) {
    if (!setNativeItemStat) return Failure("native stack quantity setter unavailable");
    UnitAny* item = nullptr;
    json result = DropRunMisc(game, player, dropper, itemLevel, seed, code, nullptr, &item);
    if (!result.value("ok", false)) return result;
    const auto* base = D2COMMON_GetItemText(item->dwTxtFileNo);
    if (Readable(base, sizeof(ItemsTxt))) {
        if (!base->bstackable && quantity == 1) return result;
        if (base->bstackable && base->dwminstack <= static_cast<DWORD>(quantity) &&
            base->dwmaxstack >= static_cast<DWORD>(quantity)) {
            if (D2COMMON_GetUnitStat(item, STAT_AMMOQUANTITY, 0) != quantity)
                setNativeItemStat(item, STAT_AMMOQUANTITY, quantity, 0);
            if (D2COMMON_GetUnitStat(item, STAT_AMMOQUANTITY, 0) == quantity) return result;
        }
    }
    result = Failure("reward stack did not retain its requested quantity");
    result["cleanup_uncertain"] = !RemoveRolledItem(game, player, item);
    return result;
}

// The caller must commit its event claim before reaching the constructor.
void RollUberSource(void* game, UnitAny* player, UnitAny* dropper,
    const ZoneSlot& zone, RoguelikeUberSources::Reward reward) {
    const unsigned chance = reward.ChanceBP(zone.absoluteDepth);
    if (!chance || !runError.empty()) return;
    static thread_local std::minstd_rand random(GetTickCount() ^ player->dwUnitId ^ 0x7dc46f13u);
    if (std::uniform_int_distribution<unsigned>(0, RoguelikeLoot::kBasisPoints - 1)(random) >= chance)
        return;
    const int itemLevel = RoguelikeLoot::RewardItemLevel(
        zone.configuredRow.wMonLvl[0], zone.depth, zone.testOnly);
    const json result = DropRunStack(game, player, dropper, itemLevel, random(), reward.code, 1);
    if (!result.value("ok", false)) ReportRunDropFailure(game, player, result);
}

void RollUberClearSources(void* game, UnitAny* player, const ZoneSlot& zone) {
    using namespace RoguelikeUberSources;
    if (zone.kind == Pending::ZoneKind::Monster) {
        RollUberSource(game, player, nullptr, zone, Sigil(zone.reward));
    } else if (BossZone(zone.kind) &&
        RoguelikeUber::Classify(zone.selectedClassId) == RoguelikeUber::Encounter::Ancients) {
        static thread_local std::minstd_rand random(GetTickCount() ^ player->dwUnitId ^ 0x349f8d45u);
        const auto* code = AncientBonus(std::uniform_int_distribution<unsigned>(
            0, RoguelikeLoot::kBasisPoints - 1)(random), random);
        if (!code) return;
        const int level = RoguelikeLoot::RewardItemLevel(
            zone.configuredRow.wMonLvl[0], zone.depth, zone.testOnly);
        const auto result = DropRunStack(game, player, nullptr, level, random(), code, 1);
        if (!result.value("ok", false)) ReportRunDropFailure(game, player, result);
    } else if (BossZone(zone.kind) && zone.bossFormation.Extras()) {
        RollUberSource(game, player, nullptr, zone, Multiple);
        if (zone.bossFormation.Extras() == 2)
            RollUberSource(game, player, nullptr, zone, Triple);
    }
}
