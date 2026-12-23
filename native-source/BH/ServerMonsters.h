#pragma once

#include <Windows.h>
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>
#include <nlohmann/json.hpp>

struct UnitAny;
struct Room1;

namespace ServerMonsters {
constexpr size_t kAttributeCount = 13;
enum class Rank { Normal, Champion, Unique };
struct Enemy {
    int classId;
    int superuniqueId = -1;
    Rank rank = Rank::Normal;
    int count;
    std::array<int, kAttributeCount> values{};
    uint16_t present = 0;
};
enum class Operation { Spawn, Inspect, Area, Observe };
// Unavailable never certifies an empty room; the caller owns witnessed-kill policy.
enum class RoomClearState { Clear, LivingHostiles, Unavailable };
bool PrepareRoomClear(std::string& error);
RoomClearState QueryRoomClear(void* game, UnitAny* player, DWORD expectedLevel, unsigned* remaining = nullptr, POINT* positions = nullptr, unsigned capacity = 0);
struct Request {
    Operation operation = Operation::Spawn;
    std::vector<Enemy> enemies;
    std::vector<DWORD> unitIds;
    std::vector<DWORD> statIds;
    std::string expectedEpoch;
    int encounterLevel = 0; // Internal zone encounter; 0 keeps normal spawns.
    bool bossEncounter = false; // A certified empty procedural arena may hold multiple named bosses.
    // Server-only, synchronous request: never populated by the external spawn parser.
    struct UrnPackSpawn { UnitAny* urn; std::array<UnitAny*, 6> members{}; };
    UrnPackSpawn* urnPack = nullptr;
    bool fortifiedPack = false;
    struct PlannedSpawn { int x, y; UnitAny* unit = nullptr; };
    PlannedSpawn* planned = nullptr;
};
bool Parse(const nlohmann::json& args, Operation operation, Request& output, std::string& error);
nlohmann::json AttributeSchema();
nlohmann::json Catalog(const nlohmann::json& args);
nlohmann::json Execute(void* game, UnitAny* serverPlayer, const Request& request);
nlohmann::json ObserveSnapshot(void* game, UnitAny* serverPlayer, const Request& request,
    bool includeRuntimeIdentity);
nlohmann::json NaturalCounters();
bool LateMonstersPending();
void FlushLateMonsters(void* game);
void RetireNaturalZone(void* game, int level);
bool ActivateRoomForRetirement(void* game, Room1* active, std::string& error);
bool EnableNaturalZone(void* game, const std::string& epoch, int level,
    const std::array<int, 4>& monsterClasses, unsigned monsterClassCount,
    int monsterLevel, std::string& error);
bool PopulateLevelRooms(void* game, UnitAny* player, int level, std::string& error,
    bool refill = false);
nlohmann::json SpawnEventNpc(void* game, UnitAny* serverPlayer, int classId,
    int x, int y);
void Clear();
}
