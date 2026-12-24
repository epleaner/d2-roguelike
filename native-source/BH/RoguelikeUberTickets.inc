// Included before ArmedReroll on the server thread. Arming never spends an
// item; the click must still match the owned unit, run, code and cube tier.
int UberTicketTier(UnitAny* item) {
    return static_cast<int>(D2COMMON_GetUnitStat(item, 185, 0));
}

bool UberOffer(const Pending::Zone& zone) {
    return BossZone(zone.kind) &&
        RoguelikeUber::Classify(zone.classId) != RoguelikeUber::Encounter::None;
}

bool PrepareUberOffer(const RoguelikeUber::Reservation& reservation,
    const Pending& choice, const std::array<bool, 255>& offered,
    Pending::Zone& zone) {
    const auto& ticket = *reservation.ticket;
    const auto& old = *choice.zoneJob;
    if (choice.runSerial != reservation.serial || choice.townEntry || old.testOnly ||
        choice.triggerSource == ticket.level || offered[ticket.level]) return false;

    // Start with a clean Boss zone, not the discarded offer's monster roster,
    // reward affixes, encounter payout flags or noncombat event state.
    zone.level = ticket.level;
    zone.kind = Pending::ZoneKind::Boss;
    zone.classId = ticket.classId;
    zone.depth = old.depth;
    zone.monsterLevel = RoguelikeAffixes::ZoneLevel(old.depth, 0);
    zone.uberTier = reservation.tier;
    return true;
}
