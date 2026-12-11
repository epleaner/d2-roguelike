// ServerMonsters.cpp: an internal Summit request must use the reserved tile,
// not the first opening around the player (which collapses the crossfire).
Room1* ReservePlannedRoom(Room1* current, UnitAny* player, int x, int y,
    std::vector<Tile>& tiles) {
    if (!Valid(player->pAct)) return nullptr;
    const Level* area = current->pRoom2->pLevel;
    unsigned visited = 0;
    for (Room1* room = player->pAct->pRoom1; room; room = room->pRoomNext) {
        if (++visited > 1024 || !Valid(room) || !Valid(room->pRoom2)) return nullptr;
        if (room->pRoom2->pLevel != area || !Valid(room->Coll)) continue;
        const CollMap& map = *room->Coll;
        const auto dx = int64_t(x) - map.dwPosGameX, dy = int64_t(y) - map.dwPosGameY;
        if (dx < 0 || dy < 0 || dx >= map.dwSizeGameX || dy >= map.dwSizeGameY) continue;
        // Reuse the monster constructor's 3x3 collision and unit clearance.
        return Reserve(room, x, y, 1, tiles, 0, 0) ? room : nullptr;
    }
    return nullptr;
}
