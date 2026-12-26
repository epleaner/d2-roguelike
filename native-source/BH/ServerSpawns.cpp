#include "ServerSpawns.h"
#include "Constants.h"
#include "D2Ptrs.h"
#include "D2Helpers.h"
#include "LabProfile.h"
#include "CharacterState.h"
#include "ServerMonsters.h"
#include "ObservationTelemetry.h"
#include "CombatTelemetry.h"
#include "RoguelikeAffixes.h"
#include "RoguelikePortalLabels.h"
#include "RoguelikeProgression.h"
#include "RoguelikeMonsterScaling.h"
#include "RoguelikeUber.h"
#include "AbyssTelemetry.h"
#include "RoguelikeInvaders.h"
#include "RoguelikeAura.h"
#include "RoguelikeUberTickets.h"
#include "RoguelikeBosses.h"
#include "RoguelikeEssences.h"
#include "RoguelikeGheed.h"
#include "MerchantQuality.h"
#include "RoguelikeLoot.h"
#include "RoguelikeUberSources.h"
#include "RoguelikeSummitGeometry.h"
#include "RoguelikeResistance.h"
#include "RoguelikeDepthMagic.h"
#include <fstream>
#include <array>
#include <detours.h>
#include <tlhelp32.h>
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <random>
#include <climits>
#include <intrin.h>
#include <charconv>
#include <string_view>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <cwchar>
#include <memory>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace RoguelikeImbuePanel {
    void Open(DWORD playerId, DWORD altarId, DWORD visitToken);
    void Result(DWORD visitToken, bool success, const char* message);
    void Invalidate();
    bool ConsumeSubmission(DWORD token, DWORD altar, DWORD item, DWORD x, DWORD y);
}
using RoguelikeSummitGeometry::kArmoryRackCount;
struct RunTile { int x = 0, y = 0; };
struct RunLayout {
    std::array<RunTile, 8> actors{};
    std::array<Room1*, 8> actorRooms{};
    std::array<RunTile, 3> portals{};
    std::array<Room1*, 3> portalRooms{};
    unsigned actorCount = 0;
    Room1* portalRoom = nullptr;
};
namespace ServerSpawns {
    void OfferChoices(void* game, int level, const RunLayout* layout = nullptr);
    bool RecordBossDefeat(void* game, UnitAny* defender, int level);
    void AwardRecoveredFinale(void* game, UnitAny* boss, int level);
    void TryCompleteClear(void* game, int level, UnitAny* starter = nullptr);
    void RestoreRoguelikeZones(bool saveSnapshot);
    void HandleRunDeath();
    bool SelectVanillaEncounterPool(unsigned depth, std::minstd_rand& random,
        const std::array<std::uint16_t, 2>& excludedPrimaries,
        unsigned excludedCount,
        RoguelikeProgression::EncounterSelection& selection,
        int& densityBaseline, std::string& error,
        unsigned availableActs = RoguelikeProgression::allCampaignActs);
    nlohmann::json RunSnapshotStatus();
}
namespace { struct RunResumeState; }
namespace {
using json = nlohmann::json;
// Exact pinned D2GAME image, source-matched to D2MOO Items.cpp, not its 1.10 addresses.
constexpr DWORD kCreateRva = 0x11490, kRollAffixRva = 0x144D0, kChatRva = 0xCDBB0, kPacketTableRva = 0xFA078;
#pragma pack(push, 1)
struct Drop {
    UnitAny* unit; void* sourceSeed; void* game; int level; DWORD unknown;
    int baseId, spawnType, x, y; Room1* room; WORD initFlags, format;
    BOOL force; int quality, quantity, minDurability, maxDurability, uniqueIndex;
    DWORD flags, seed, itemSeed; int earLevel, quantityOverride; char name[16];
    int prefixes[3], suffixes[3]; DWORD generationFlags;
};
#pragma pack(pop)
static_assert(sizeof(Drop) == 0x84, "Exact item constructor layout required");
using Create = UnitAny* (__stdcall*)(void*, Drop*, int);
using Chat = int (__fastcall*)(void*, UnitAny*, BYTE*, int);
using RollAffix = WORD (__stdcall*)(UnitAny*, int, int, int, int, int, int);
struct Entry { Chat callback; int flag; };
static_assert(sizeof(Entry) == 8, "Exact server callback table required");
struct Property { int id, value; WORD layer; };
struct Pending {
    std::string id, fingerprint, expectedEpoch;
    DWORD playerId = 0, seed = 1;
    int baseId = -1, quality = 2, uniqueId = -1, setId = -1, level = 99;
    std::array<int, 3> prefixes{}, suffixes{};
    std::vector<Property> properties;
    bool running = false, completed = false;
    bool exactAffixes = false;
    json result;
    std::optional<ServerMonsters::Request> monsterJob;
    std::optional<std::pair<int, int>> portalJob;
    std::optional<int> triggerJob;
    bool runArm = false;
    bool runStart = false; // Bound native RPC and plain chat share StartTownRun.
    bool townEntry = false; // Unlinked town trigger; arms before its first one-way warp.
    int triggerSource = 0;
    std::uint64_t runSerial = 0;
    DWORD portalReplacementId = 0; // Internal choice only; never a caller-supplied RPC.
    enum class ZoneKind : BYTE { Monster, Boss, Merchant, Shrine, Chest, Forge, Armory, EvilUrns, Imbue, Malus, TreasureFallen };
    using RewardFocus = RoguelikeLoot::RewardFocus;
    struct Zone {
        int level, classId, monsterLevel, density, magicFind;
        int depth = 0;
        RoguelikeAffixes::Roll affixes{};
        ZoneKind kind = ZoneKind::Monster;
        BYTE otherShrine = 0;
        RewardFocus reward = RewardFocus::Equipment;
        int bossSuperuniqueId = -1;
        BYTE secondOtherShrine = 0;
        bool testOnly = false;
        int marketAct = 0;
        bool merchantRoleOverride = false;
        std::array<int, 3> merchantRoleClasses{};
        bool essenceStocked = false;
        bool uberSold = false;
        unsigned gheedSold = 0;
        bool resumeCleared = false;
        bool replayCombat = false;
        int densityBaseline = 0;
        std::array<int, 4> monsterClasses{};
        unsigned monsterClassCount = 0;
        std::array<std::uint8_t, 3> forgeEffects{};
        std::array<DWORD, 3> forgeObjectIds{};
        unsigned forgeCount = 0;
        int forgeSelection = -1;
        bool forgeTokenDropped = false;
        DWORD forgeTokenId = 0;
        std::array<int, kArmoryRackCount> armoryRemaining{};
        bool imbueSpent = false;
        bool malusGuardDead = false, malusClaimed = false;
        unsigned fallenCount = 0, fallenHalfMask = 0, fallenKilledMask = 0;
        std::array<bool, 5> urnOpened{};
        unsigned urnClearedMask = 0;
        RoguelikeBosses::Formation bossFormation{};
        bool bossDeathLootPaid = false;
        bool bossRewardsPaid = false;
        int lootScaleBP = 0;
        bool legacySummit = false; // Only an existing optional-event route may retain the old Summit.
        int absoluteDepth = 0;
        json encounter;
        int uberTier = 0;
    };
    std::optional<Zone> zoneJob;
    int offerIndex = -1;
    bool retireJob = false, retireCommit = false;
    int retireFrom = 0;
    bool levelInventory = false;
    bool includeSummitLeases = false;
    bool resumeRun = false;
    std::shared_ptr<RunResumeState> resumeSnapshot;
    std::optional<json> traceJob;
};
bool BossZone(Pending::ZoneKind kind) {
    return kind == Pending::ZoneKind::Boss;
}
bool ImmediateThreeChoices(Pending::ZoneKind kind) {
    return kind == Pending::ZoneKind::Armory || kind == Pending::ZoneKind::EvilUrns ||
        kind == Pending::ZoneKind::Chest || kind == Pending::ZoneKind::Shrine ||
        kind == Pending::ZoneKind::Imbue || kind == Pending::ZoneKind::Malus ||
        kind == Pending::ZoneKind::TreasureFallen;
}
bool RequiresThreeExits(Pending::ZoneKind kind) {
    return kind == Pending::ZoneKind::Merchant || ImmediateThreeChoices(kind);
}
bool SummitHunt(Pending::ZoneKind kind) {
    return kind == Pending::ZoneKind::Malus || kind == Pending::ZoneKind::TreasureFallen;
}
bool CombatZone(Pending::ZoneKind kind) {
    return kind == Pending::ZoneKind::Monster || BossZone(kind) ||
        kind == Pending::ZoneKind::EvilUrns || SummitHunt(kind);
}
bool SummitEvent(Pending::ZoneKind kind) {
    return kind == Pending::ZoneKind::Forge || ImmediateThreeChoices(kind);
}
std::mutex mutex;
std::condition_variable completedRequest;
std::vector<std::shared_ptr<Pending>> requests;
// Portal nonces are never evicted: a timed-out or uncertain mutation must not replay; 4096 is a bounded per-process safety cap.
std::map<std::string, std::pair<std::string, json>> portalReceipts;
// The 64-request queue evicts completed entries during full-room sweeps.
std::map<std::string, std::shared_ptr<Pending>> ownedJobs;
struct ObservedHireNames {
    std::string epoch;
    DWORD playerId = 0;
    int area = 0;
    std::vector<WORD> available;
};
ObservedHireNames observedHireNames; // Guarded by mutex; never trust a caller's guessed merc name.
std::map<int, std::string> selectedTriggerEpochBySource;
std::array<int, 255> runRouteNext{};
std::array<int, 255> runRouteParent{};
struct RunResumeState {
    RoguelikeLoot::SetDiscoveries setPieces;
    bool active = false;
    bool rootCleared = false;
    bool starterSettled = false;
    int rootLevel = 20;
    std::string snapshotPath;
    std::vector<Pending::Zone> offers;
    Pending::Zone zone{};
    RoguelikeLoot::ChestProgress chestSettled{};
    std::array<int, RoguelikeLoot::kMaximumChestUniqueIds> chestUniqueIds{};
    unsigned chestUniqueCount = 0;
};
RunResumeState runResume;
RoguelikeLoot::SetDiscoveries runSetPieces;
std::mutex runResumeContinuationMutex;
json lastRunSnapshotStatus = {{"attempted", false}, {"reason", "no_exit_observed"}};
// Loaded TXT is process-wide. Preserve each original across visits until teardown.
#include "RoguelikeUberMarket.inc"
struct ZoneSlot {
    LevelsTxt original{};
    LevelsTxt configuredRow{};
    int rolledDensity = 0;
    bool configured = false;
    int magicFind = 0;
    int depth = 0;
    int densityBaseline = 0;
    DWORD regionDensity = 0;
    int originalRegionLevel = 0, originalRegionBaseLevel = 0;
    bool testOnly = false;
    bool legacySummit = false;
    int townAct = 0;
    const RoguelikeSummitGeometry::EventPreset* preset = nullptr;
    const RoguelikeSummitGeometry::EncounterPreset* smallPreset = nullptr;
    bool merchantRoleOverride = false;
    std::array<int, 3> merchantRoleClasses{};
    RoguelikeEssences::MarketOffer essenceOffer{};
    UberMarket::Offer uberOffer{};
    unsigned gheedSold = 0;
    json bossEssence;
    RoguelikeAffixes::Roll affixes{};
    Pending::ZoneKind kind = Pending::ZoneKind::Monster;
    BYTE otherShrine = 0;
    Pending::RewardFocus reward = Pending::RewardFocus::Equipment;
    BYTE secondOtherShrine = 0;
    int bossSuperuniqueId = -1;
    int selectedClassId = -1;
    std::array<int, 4> selectedMonsterClasses{};
    unsigned selectedMonsterClassCount = 0;
    std::array<std::uint8_t, 3> forgeEffects{};
    std::array<DWORD, 3> forgeObjectIds{};
    unsigned forgeCount = 0;
    int forgeSelection = -1;
    bool forgeTokenDropped = false;
    DWORD forgeTokenId = 0;
    std::array<DWORD, 1> imbueAltarIds{};
    DWORD imbueVisitToken = 0;
    bool imbueSpent = false;
    json imbueResult;
    std::array<DWORD, 1> malusIds{};
    UnitAny* malusGuard = nullptr;
    DWORD malusGuardId = 0;
    bool malusGuardDead = false, malusClaimed = false;
    json malusDrops;
    std::array<UnitAny*, 3> fallenUnits{};
    std::array<DWORD, 3> fallenIds{};
    unsigned fallenCount = 0, fallenHalfMask = 0, fallenKilledMask = 0;
    json fallenDrops;
    std::array<DWORD, kArmoryRackCount> armoryRackIds{};
    std::array<int, kArmoryRackCount> armoryRemaining{};
    std::array<json, kArmoryRackCount> armoryRackDrops{};
    std::array<DWORD, 5> urnIds{};
    std::array<bool, 5> urnOpened{};
    unsigned urnClearedMask = 0;
    RoguelikeBosses::Formation bossFormation{};
    bool bossDeathLootPaid = false;
    bool bossRewardsPaid = false;
    int lootScaleBP = 0;
    json fortifiedPack; // Server identities at construction, not snapshot state.
    json encounter;
    bool replayCombat = false, killedHostile = false;
    json invaders;
    RoguelikeUberSources::Invaders sourceInvaders;
    int uberTier = 0;
    bool suppressUberPresets = false;
    bool replayUberPresets = false;
    std::vector<Room2*> retiredPresetRooms;
    json bossRewards;
    // Forge UnitAny records retain native room pointers until tome retirement.
    struct SummitLease {
        Act* act = nullptr;
        Room2* room2 = nullptr;
        DWORD level = 0;
        int x = 0, y = 0;
        bool held = false, releaseAttempted = false;
    };
    std::array<SummitLease, 4> summitRoomLeases{};
    unsigned summitRoomLeaseCount = 0;
    struct SummitLeaseDiagnostic {
        Room2* room2 = nullptr;
        DWORD level = 0;
        int x = 0, y = 0;
        WORD acquireBefore = 0, acquireAfter = 0;
        WORD releaseBefore = 0, releaseAfter = 0;
        bool acquireAfterKnown = false;
        bool releaseBeforeKnown = false, releaseAfterKnown = false;
        bool held = false, releaseAttempted = false, releaseConfirmed = false;
        bool acquireConfirmed = false, uncertain = false;
    };
    std::array<SummitLeaseDiagnostic, 4> summitLeaseDiagnostics{};
    unsigned summitLeaseDiagnosticCount = 0;
    int absoluteDepth = 0;
    bool reusable = false;
    bool recycledCombat = false;
    std::string recycleError;
    unsigned pendingCensuses = 0;
};
std::array<ZoneSlot, 255> zoneSlots{};
// Client and server cast on different threads. Publish GUIDs, never unit pointers.
std::array<std::array<std::atomic<DWORD>, 4>, 255> treasureTowerGuids{};
std::array<DWORD, 4> TreasureTowerIds(unsigned level);
bool ReleaseSummitRoomLeases(ZoneSlot& zone, std::string& error);
LevelsTxt* zoneRows = nullptr;
std::string zoneEpoch;
void* zoneGame = nullptr;
// PD2 stores one active map-affix context per game, not per region. Keep the
// full selected context across its one-way arena until the next choice.
void* mapMonsterGame = nullptr;
std::string mapMonsterEpoch;
WORD mapMonsterCount = 0, mapPlayerCount = 0, mapGlobalCount = 0;
std::array<BYTE, 0x400> mapMonsterBytes{}, mapPlayerBytes{};
std::array<BYTE, 0xC0> mapGlobalBytes{};
int mapPlayerAppliedArea = 0;
int mapPlayerBeforeMagicFind = 0, mapPlayerAfterMagicFind = 0;
static_assert(RoguelikeProgression::forgeEffectCount == RoguelikeDepthMagic::kEffects.size());
using RoguelikeDepthMagic::DepthCoefficients;
using RoguelikeDepthMagic::DepthValues;
struct DepthMagicState {
    void* game = nullptr;
    DWORD playerId = 0;
    StatList* list = nullptr;
    int area = 0;
    std::uint64_t runSerial = 0;
    DepthValues bonus{};
};
DepthMagicState depthMagic; // Mutated only by the verified server callbacks.
RoguelikeDepthMagic::DepthSession depthSession;
using RoguelikeDepthMagic::DepthSnapshot;
using RoguelikeDepthMagic::SheetValues;
using RoguelikeDepthMagic::kSheetStats;
std::atomic<DepthSnapshot> depthSnapshot{DepthSnapshot{}};
std::atomic<bool> depthMagicActive{false};
std::atomic<int> fallenPulseLevel{0}; // Only the server inspects runner health and pays milestones.
unsigned mapMonsterApplied = 0;
unsigned mapMonsterStockExisting = 0;
unsigned mapMonsterMissing = 0;
DWORD mapMonsterSampleUnit = 0;
int mapMonsterSampleArea = 0;
int mapMonsterSampleBefore = 0;
int mapMonsterSampleAfter = 0;
std::atomic<void*> runGame{nullptr};
std::atomic<bool> runDeathHandled{false};
UnitAny* runPlayer = nullptr; // Server-thread only; cleared before game teardown.
std::string runEpoch;
std::string runCharacterName; // Owned while the player record is valid; used during teardown.
DWORD runCharacterClass = 0;
std::atomic<int> runStage{0};
// A normal client skill selection is required; keep its temporary skill stable.
std::atomic<bool> runAuraPending{false};
enum class RunAuraCastState : int { Idle, Send, Sent, Failed };
std::atomic<RunAuraCastState> runAuraCastState{RunAuraCastState::Idle};
std::atomic<WORD> runAuraCastSkill{0};
std::atomic<DWORD> runAuraCastTarget{0};
std::atomic<DWORD> runAuraCastTargetType{UNIT_PLAYER};
struct RunAuraStatus {
    void* game = nullptr;
    DWORD playerId = 0;
    const RoguelikeAura::Config* config = nullptr;
    std::string epoch;
    DWORD activationDeadlineFrame = 0;
    DWORD endFrame = 0;
    DWORD itemId = 0;
    Skill* previousFirst = nullptr;
    Skill* previousRight = nullptr;
    Skill* previousUsed = nullptr;
    std::string error;
};
RunAuraStatus runAura; // Server-thread only; client reads the atomic packet state.
Skill runAuraTemporarySkill{};
bool ClearRunAuraSkill(void* game, UnitAny* player);
const SkillsTxt* RunAuraSkill(const RoguelikeAura::Config* config);
std::atomic<bool> runStarterSettled{false};
std::atomic<bool> runBossKillWitness{false}; // Server-certified death; client only requests a later census.
std::atomic<bool> runClearRetry{false}; // Server census pending for the current encounter.
std::atomic<bool> runChoicePlacementPending{false};
constexpr int kAbyssVoicePending = -1;
constexpr int kAbyssVoiceAttempted = -2;
std::atomic<int> abyssEntryVoice{0};
std::atomic<int> pendingPortalSound{0}, lastPortalSound{0};
int runArrivalLevel = 0; // Server-thread-only target while the fresh room is constructed.
int runRootLevel = 0; // Current checkpoint, reached directly from town on resume.
void* runAreaUsageGame = nullptr;
std::string runAreaUsageEpoch;
std::array<bool, 255> runUsedAreas{}; // A used slot must pass retirement before re-entry.
std::array<bool, 255> runCleared{};
std::array<bool, 255> runRetiredDestinations{}; // Rerolled away this round.
std::array<bool, 255> runPopulationReady{};
std::array<std::atomic<bool>, 255> runWholePopulationReady{};
constexpr BYTE kEncounterDegraded = 4, kEncounterBuilding = 5;
std::array<BYTE, 255> runEncounters{}; // 0 awaiting, 1 natural, 2 seeded, 3 failed, 4 degraded, 5 constructing.
std::string runEncounterWarning; // Only exposed for the active degraded room.
std::array<DWORD, 255> runBossUnit{};
std::array<RoguelikeBosses::BossDefeats, 255> runBossDefeats{};
struct BossDamageSource { DWORD id = 0; UnitAny* unit = nullptr; WORD nativeLevel = 0; };
std::array<BossDamageSource, 3 * 17> runBossDamageSources{}; // Three bosses, up to 16 native adds each.
unsigned runBossDamageCount = 0;
unsigned runScaledHits = 0;
unsigned runScaledMissileHits = 0;
std::array<int, 7> hitBefore{}, hitAfter{};
unsigned runBossProjectileHits = 0;
int runBossProjectileOriginal = 0, runBossProjectileApplied = 0;
unsigned runBossProjectileComponent = 0;
unsigned runRejectedMissileOwners = 0;
unsigned runObservedMissileDamage = 0;
unsigned runOtherAttackerDamage = 0;
struct MissileDamageSample { DWORD id = 0, classId = 0, type = 0, ownerType = 0, ownerId = 0; };
MissileDamageSample runMissileDamageSample{};
int runDamageOriginal = 0, runDamageApplied = 0;
unsigned runDamageComponent = 0;
WORD runDamageNativeLevel = 0;
bool runDamageMissile = false;
std::array<std::array<DWORD, 6>, 255> runShrineIds{};
std::array<std::array<DWORD, 2>, 255> runClearRewardIds{};
std::array<std::array<DWORD, RoguelikeLoot::kTreasureChests>, 255> runChestIds{};
std::array<std::array<std::array<DWORD, RoguelikeLoot::kMaximumChestRewardIds>, RoguelikeLoot::kTreasureChests>, 255> runChestRewardIds{};
std::array<std::array<BYTE, RoguelikeLoot::kTreasureChests>, 255> runChestRewardCounts{};
std::array<std::array<int, RoguelikeLoot::kMaximumChestUniqueIds>, 255> runChestUniqueIds{};
std::array<unsigned, 255> runChestUniqueCounts{};
std::array<RoguelikeLoot::ChestProgress, 255> runChestSettled{};
std::string runError;
std::string runDropError;
unsigned runDropFailureCount = 0;
std::array<std::uint64_t, 2048> runKillLootLedger{};
int runKillLootLedgerLevel = 0;
unsigned runChoiceSerial = 0;
std::uint64_t runEntrySerial = 0;
enum class AutoEntrance { Waiting, Queued, Handled };
std::atomic<AutoEntrance> autoEntrance{AutoEntrance::Waiting};
constexpr char kAutoEntranceCommand[] = "run autostart";
std::uint64_t runActiveSerial = 0;
constexpr unsigned kZoneAreaAffix = RoguelikeAffixes::kElevated;
const AutoMagicTxt* ZoneAffix(unsigned id) {
    if (id == kZoneAreaAffix) return nullptr;
    D2MagicAffixDataTbl* table = D2COMMON_10492_DATATBLS_GetMagicAffixDataTables();
    return table && table->pMagicAffixTxt && id &&
        id <= static_cast<unsigned>(table->nMagicAffixTxtRecordCount) ?
        &table->pMagicAffixTxt[id - 1] : nullptr;
}
const char* ZoneAffixName(unsigned id) {
    if (id == kZoneAreaAffix) return "Elevated";
    const AutoMagicTxt* affix = ZoneAffix(id);
    if (affix && affix->dwGroup == 318) return "of Fortune";
    if (affix && affix->dwGroup == 150) return "Fortunate";
    return affix ? affix->szName : "";
}
json ZoneAffixReceipt(const RoguelikeAffixes::Roll& roll) {
    json modifiers = json::array(), stats = json::array();
    for (unsigned i = 0; i < roll.count; ++i) {
        const auto& modifier = roll.modifiers[i];
        modifiers.push_back({{"id", modifier.id},
            {"name", ZoneAffixName(modifier.id)}});
    }
    for (unsigned i = 0; i < roll.statCount; ++i) {
        const auto& stat = roll.stats[i];
        stats.push_back({{"map_stat", stat.mapStat}, {"layer", stat.layer},
            {"category", stat.category}, {"value", stat.value}});
    }
    return {{"rarity", RoguelikeAffixes::Name(roll.quality)},
        {"affixes", std::move(modifiers)}, {"stats", std::move(stats)},
        {"area_level_bonus", roll.areaLevel},
        {"density_bonus_percent", roll.densityPercent},
        {"magic_find_bonus", roll.magicFind},
        {"reward_bonus_bp", roll.rewardBonusBP},
        {"monster_health_bonus_percent", roll.monsterHealthPercent}};
}
bool Readable(const void* address, size_t size);
bool PortalArea(UnitAny* player, int expected);
// S14 Patch #2 builds two Automap Options pages. Borrow their initialized
// cells only while the page is open; PD2 still owns and frees the originals.
struct MapPage { int count, spacing, baseline, cursor, height, reserved; };
struct MapRow {
    int type, expansion, y;
    char name[260];
    void* enabled;
    void (__fastcall* change)(MapRow*);
    void (__fastcall* load)(MapRow*);
    void (__fastcall* refresh)(MapRow*);
    int choices, value, reserved;
    char choiceNames[4][260];
    void* label;
    void* cells[4];
};
static_assert(sizeof(MapPage) == 24 && sizeof(MapRow) == 0x550);
static_assert(offsetof(MapRow, value) == 0x124 && offsetof(MapRow, label) == 0x53c);
MapPage mapPage{};
MapRow mapRows[10]{};
MapRow* monsterRow = nullptr;
void* originalPageSelection = nullptr;
void* originalOptionLabel = nullptr;
void* afterOptionLabel = nullptr;
BYTE* settingsModule = nullptr;
std::atomic<bool>& MonsterDotsEnabled();
void __fastcall ChangeMonsterVisibility(MapRow* row);
void __fastcall ExtendAutomapPage(MapPage** page, MapRow** rows) {
    if (page != *reinterpret_cast<MapPage***>(settingsModule + 0x5d89ec) ||
        rows != *reinterpret_cast<MapRow***>(settingsModule + 0x5d892c)) return;
    const bool expansion = *rows == reinterpret_cast<MapRow*>(settingsModule + 0x476c88);
    if (!expansion && *rows != reinterpret_cast<MapRow*>(settingsModule + 0x4916c0)) return;
    if (*page != reinterpret_cast<MapPage*>(settingsModule + (expansion ? 0x470218 : 0x48f6b0)) ||
        (*page)->count != (expansion ? 9 : 6)) return;
    const int back = (*page)->count - 1;
    const auto& party = (*rows)[expansion ? 5 : 3];
    if (strcmp((*rows)[0].name, "AutoMapOptions") || strcmp((*rows)[back].name, "SPrevious") ||
        strcmp(party.name, "AutoMapParty") || party.type != 1 || party.choices != 2 ||
        !party.cells[0] || !party.cells[1]) return;
    mapPage = **page;
    ++mapPage.count;
    std::copy_n(*rows, back, mapRows);
    mapRows[back + 1] = (*rows)[back];
    monsterRow = &mapRows[back];
    *monsterRow = party;
    monsterRow->change = ChangeMonsterVisibility;
    monsterRow->load = monsterRow->refresh = nullptr;
    monsterRow->value = MonsterDotsEnabled().load() ? 1 : 0;
    *rows = mapRows;
    *page = &mapPage;
}
// Before PD2 selects Previous, EDX/EAX point to the current page and row slots.
__declspec(naked) void SelectOptionsPage() {
    __asm {
        pushad
        mov ecx, edx
        mov edx, eax
        call ExtendAutomapPage
        popad
        jmp dword ptr [originalPageSelection]
    }
}
void __fastcall DrawMonsterLabel(int baseline) {
    const DWORD font = D2WIN_SetTextSize(D2FONT_FONT30);
    wchar_t label[] = L"Show Monsters";
    D2WIN_DrawText(label, int(*p_D2CLIENT_ScreenSizeX) / 2 - 230, baseline + 4, 4, 0);
    D2WIN_SetTextSize(font);
}
// Only replace the left-hand DC6 label. The game draws the localized Yes/No,
// handles mouse and keyboard input, and positions the selection markers.
__declspec(naked) void DrawOptionLabel() {
    __asm {
        lea eax, [ecx + edi]
        cmp eax, dword ptr [monsterRow]
        jne stock
        pushad
        mov ecx, ebx
        call DrawMonsterLabel
        popad
        jmp dword ptr [afterOptionLabel]
    stock:
        jmp dword ptr [originalOptionLabel]
    }
}
bool AttachAutomapOptions(BYTE* client) {
    settingsModule = reinterpret_cast<BYTE*>(GetModuleHandleA("ProjectDiablo.dll"));
    if (!client || !settingsModule || !D2WIN_SetTextSize || !D2WIN_DrawText) return false;
    const BYTE select[] = {0x8b,0x02,0x5f,0x5e,0x5b,0x8b,0x08,0xa1};
    const BYTE label[] = {0x8b,0x8c,0x0f,0x3c,0x05,0x00,0x00,0x99,0x6a,0xff};
    BYTE* selection = settingsModule + 0x2c3574;
    BYTE* draw = client + 0x653b8;
    if (!Readable(settingsModule + 0x5d89ec, sizeof(void*)) ||
        !Readable(settingsModule + 0x5d892c, sizeof(void*)) ||
        !Readable(selection, sizeof(select)) || memcmp(selection, select, sizeof(select)) ||
        !Readable(draw, 0x29) || draw[0] != 0xa1 || draw[0x24] != 0xa1 ||
        memcmp(draw + 5, label, sizeof(label)) || memcmp(draw + 1, draw + 0x25, 4)) return false;
    originalPageSelection = selection;
    originalOptionLabel = draw;
    afterOptionLabel = draw + 0x24;
    return DetourAttach(&originalPageSelection, reinterpret_cast<void*>(SelectOptionsPage)) == NO_ERROR &&
        DetourAttach(&originalOptionLabel, reinterpret_cast<void*>(DrawOptionLabel)) == NO_ERROR;
}
// PD2 S14 clears ten shrine lists on map entry. Leave the original lists and
// expiry events alone for the run player; do not bypass the rest of map setup.
void* originalMapShrineClear = nullptr;
void* afterMapShrineClear = nullptr;
bool __fastcall KeepRunShrines(void* game, UnitAny* player, int level) {
    const int active = runArrivalLevel ? runArrivalLevel : runStage.load();
    return game && game == runGame.load() && player == runPlayer &&
        level == active && level >= 138 && level <= 254 && zoneSlots[level].configured;
}
__declspec(naked) void MapShrineClearHook() {
    __asm {
        push dword ptr [ebp + 0x10]
        mov edx, esi
        mov ecx, edi
        call KeepRunShrines
        test al, al
        jz stock
        jmp dword ptr [afterMapShrineClear]
    stock:
        jmp dword ptr [originalMapShrineClear]
    }
}
bool AttachMapShrineClear() {
    BYTE* pd = reinterpret_cast<BYTE*>(GetModuleHandleA("ProjectDiablo.dll"));
    if (!pd) return false;
    BYTE* first = pd + 0x38b0de;
    constexpr BYTE states[] = {128,129,137,135,132,131,130,133,134,136};
    constexpr BYTE next[] = {0xff,0x75,0x10,0x8d,0x87,0xfa,0x21,0,0,0x8b,0xd6};
    BYTE* end = first + sizeof(states) * 12;
    if (!Readable(first, end - first + sizeof(next)) || memcmp(end, next, sizeof(next)))
        return false;
    BYTE* site = first;
    for (BYTE state : states) {
        // mov edx,state; mov ecx,esi; call RemoveState
        const BYTE args[] = {0xba,state,0,0,0,0x8b,0xce,0xe8};
        int displacement;
        memcpy(&displacement, site + 8, sizeof(displacement));
        if (memcmp(site, args, sizeof(args)) || displacement != (pd + 0x37f4f0) - (site + 12))
            return false;
        site += 12;
    }
    originalMapShrineClear = first;
    afterMapShrineClear = end;
    return DetourAttach(&originalMapShrineClear, reinterpret_cast<void*>(MapShrineClearHook)) == NO_ERROR;
}
// Authenticated client level-entry renderer; non-run areas retain the stock DC6.
using EntryBanner = void (__cdecl*)();
EntryBanner originalEntryBanner = nullptr;
std::atomic<int> drawnEntryBannerArea{0};
void __cdecl AbyssEntryBanner() {
    static int lastArea = 0;  // Only the client render thread calls this.
    static DWORD started = 0;
    const int area = runStage.load(std::memory_order_acquire);
    if (area <= 1 || !PortalArea(D2CLIENT_GetPlayerUnit(), area)) {
        if (lastArea) {
            lastArea = 0;
            drawnEntryBannerArea.store(0, std::memory_order_release);
        }
        originalEntryBanner();
        return;
    }
    const DWORD now = GetTickCount();
    if (lastArea == area && now - started >= 2400) return;
    constexpr wchar_t prefix[] = L"The Abyss - Level ";
    const wchar_t* name = D2CLIENT_GetLevelName(area);
    if (!Readable(name, 40 * sizeof(wchar_t)) ||
        (wcsncmp(name, prefix, _countof(prefix) - 1) &&
         wcsncmp(name, RoguelikePortalLabels::ForgeZoneName, 40)) ||
        !wmemchr(name, L'\0', 40)) {
        originalEntryBanner();
        return;
    }
    const bool firstFrame = lastArea != area;
    if (firstFrame) {
        lastArea = area;
        started = now;
    }
    const DWORD font = D2WIN_SetTextSize(3);
    DWORD width = 0, fontFile = 0;
    wchar_t title[40];
    wcscpy_s(title, name);
    D2WIN_GetTextWidthFileNo(title, &width, &fontFile);
    D2WIN_DrawText(title, (int(*p_D2CLIENT_ScreenSizeX) - int(width)) / 2,
        int(*p_D2CLIENT_ScreenSizeY) / 3, 4, 0);
    D2WIN_SetTextSize(font);
    if (firstFrame)
        drawnEntryBannerArea.store(area, std::memory_order_release);
}
// D2Client S14 Patch #2 (unchanged from S13) RVA A5D90 receives UnitAny in EAX; this getter is not the
// portal-special hover renderer. Never mutate shared ObjectTxt (class 60).
struct ChoiceName {
    DWORD playerId;
    int source;
    std::string epoch;
    wchar_t text[2048];
};
std::map<DWORD, ChoiceName> choiceNames; // Guarded by mutex, as are ownedJobs and receipts.
struct RunOwnedObject {
    void* game = nullptr;
    UnitAny* unit = nullptr;
    ObjectPath* path = nullptr;
    Room1* room = nullptr;
    Room2* room2 = nullptr;
    Level* level = nullptr;
    DWORD unitId = 0, playerId = 0, area = 0, classId = 0;
};
constexpr size_t kRunOwnedObjectCapacity = 512;
std::array<RunOwnedObject, kRunOwnedObjectCapacity> runOwnedObjects{};
size_t runOwnedObjectCount = 0;
bool RemoveOwnedObject(void* game, UnitAny* player, DWORD id, UnitAny* expected,
    const char** failureReason = nullptr, bool commit = true);
bool ReleaseSelectedTarget(UnitAny* player);
void ForgetRunOwnedObject(void* game, DWORD id, UnitAny* expected);
bool RunOwnedObjectMatches(void* game, const RunOwnedObject& owned,
    UnitAny* object);
void* originalUnitName = nullptr;
bool unitNameInstalled = false;
bool AttachArmoryRackOperators(BYTE* server);
bool IsArmoryRackClass(DWORD id);
constexpr DWORD kEvilUrnClass = 466;
bool AttachEvilUrnOperator(BYTE* server);
constexpr DWORD kImbueAltarClass = 376;
bool AttachImbueAltarOperator(BYTE* server);
constexpr DWORD kMalusClass = 108;
bool AttachMalusOperator(BYTE* server);
bool AttachTreasureTowerCasts(BYTE* server, BYTE* client);
wchar_t* __cdecl NamedChoice(UnitAny* unit) {
    if (!unit || !Readable(unit, sizeof(UnitAny)) || unit->dwType != UNIT_OBJECT ||
        (unit->dwTxtFileNo != 60 && unit->dwTxtFileNo != 193 &&
         unit->dwTxtFileNo != kImbueAltarClass && unit->dwTxtFileNo != kMalusClass)) return nullptr;
    UnitAny* player = D2CLIENT_GetPlayerUnit();
    if (!player || !Readable(player, sizeof(UnitAny)) || player->dwType != UNIT_PLAYER ||
        !Readable(player->pPath, sizeof(Path)) ||
        !Readable(player->pPath->pRoom1, sizeof(Room1)) ||
        !Readable(player->pPath->pRoom1->pRoom2, sizeof(Room2)) ||
        !Readable(player->pPath->pRoom1->pRoom2->pLevel, sizeof(Level)) ||
        !Readable(unit->pObjectPath, sizeof(ObjectPath)) ||
        !Readable(unit->pObjectPath->pRoom1, sizeof(Room1)) ||
        !Readable(unit->pObjectPath->pRoom1->pRoom2, sizeof(Room2)) ||
        !Readable(unit->pObjectPath->pRoom1->pRoom2->pLevel, sizeof(Level)))
        return nullptr;
    thread_local wchar_t copy[2048];
    std::lock_guard<std::mutex> lock(mutex);
    const auto found = choiceNames.find(unit->dwUnitId);
    if (found == choiceNames.end() || found->second.playerId != player->dwUnitId ||
        !PortalArea(player, found->second.source) ||
        unit->pObjectPath->pRoom1->pRoom2->pLevel->dwLevelNo != found->second.source ||
        !ObservationTelemetry::MatchesEpoch(found->second.epoch)) return nullptr;
    wcscpy_s(copy, found->second.text);
    return copy; // Both pinned client callers copy this before the next getter invocation.
}
// Preserve the custom EAX input when falling through to Detours' trampoline.
__declspec(naked) wchar_t* UnitNameHook() {
    __asm {
        push eax
        push ecx
        push edx
        push eax
        call NamedChoice
        add esp, 4
        pop edx
        pop ecx
        test eax, eax
        jz original
        add esp, 4
        ret
    original:
        pop eax
        jmp dword ptr [originalUnitName]
    }
}
// Portal-special hover at C1085 resolves the destination byte through
// GetLevelName instead of the generic unit-name path. EBP is the hovered unit.
void* originalHoverCall = nullptr;
BYTE* hoverAfterCall = nullptr;
__declspec(naked) wchar_t* PortalHoverHook() {
    __asm {
        push ecx
        push edx
        push esi
        push ebp
        call NamedChoice
        add esp, 4
        pop esi
        pop edx
        pop ecx
        test eax, eax
        jz original
        jmp dword ptr [hoverAfterCall]
    original:
        jmp dword ptr [originalHoverCall]
    }
}
sgptDataTable* Tables();
bool RewardTables(D2ItemDataTbl*& bases, sgptDataTable*& records);
bool RewardBase(const D2ItemDataTbl* table, const sgptDataTable* itemTypes,
    int index, int itemLevel, int playerLevel, bool starter, int sockets,
    RoguelikeLoot::BaseKind kind = RoguelikeLoot::BaseKind::Equipment,
    int charmSize = 0);
static_assert(offsetof(ItemsTxt, dwnormcode) == 0x84 &&
    offsetof(ItemsTxt, dwubercode) == 0x88 &&
    offsetof(ItemsTxt, dwultracode) == 0x8C &&
    offsetof(ItemsTxt, bgemsockets) == 0x138 &&
    offsetof(ItemsTxt, nType) == 0x11E, "pinned S13 item table fields");
void* originalStoreItem = nullptr;
void* originalMarketRandom = nullptr;
using MarketStorePage = BYTE (__stdcall*)(UnitAny*);
MarketStorePage originalMarketStorePage = nullptr;
// Publish only the merchant class and server-issued stock GUID to the
// shared client/server quote routine. Never use a server pointer on the UI thread.
std::atomic<std::uint64_t> essenceQuoteId{0};
RoguelikeGheed::Quotes gheedQuotes{};
std::array<std::atomic<DWORD>, MerchantQuality::kStarterStock.size()> starterQuoteIds{};
void ClearStarterQuotes() {
    for (auto& id : starterQuoteIds) id.store(0, std::memory_order_release);
}
const MerchantQuality::StarterBase* StarterQuote(DWORD id) {
    if (!id) return nullptr;
    for (size_t i = 0; i < starterQuoteIds.size(); ++i)
        if (starterQuoteIds[i].load(std::memory_order_acquire) == id)
            return &MerchantQuality::kStarterStock[i];
    return nullptr;
}
// S14 redirects D2Common ordinal 10107 through ProjectDiablo+3A3CE0.
// Hook the six-argument PD2 implementation so normal quotes retain its rules.
using MarketPrice = DWORD (__stdcall*)(UnitAny*, UnitAny*, DWORD, void*, DWORD, DWORD);
MarketPrice originalMarketPrice = nullptr;
DWORD __stdcall MarketPriceHook(UnitAny* player, UnitAny* item, DWORD difficulty,
    void* quest, DWORD vendor, DWORD transaction) {
    if (!transaction && vendor == RoguelikeGheed::kVendor && item &&
        item->dwType == UNIT_ITEM && gheedQuotes.Find(item->dwUnitId) >= 0)
        return RoguelikeGheed::kPrice;
    const auto quote = essenceQuoteId.load(std::memory_order_acquire);
    if (transaction == 0 && quote && item && item->dwType == UNIT_ITEM &&
        quote == RoguelikeEssences::QuoteId(vendor, item->dwUnitId))
        return RoguelikeEssences::kPrice;
    if (!transaction && item && item->dwType == UNIT_ITEM && UberMarket::Matches(vendor, item->dwUnitId)) {
        const auto* base = D2COMMON_GetItemText(item->dwTxtFileNo);
        const unsigned price = base ? UberMarket::Price(base->dwcode) : 0;
        if (price) return price;
    }
    const DWORD native = originalMarketPrice(player, item, difficulty, quest, vendor, transaction);
    if (!transaction && native > MerchantQuality::kStarterPriceCap &&
        item && item->dwType == UNIT_ITEM && item->pItemData && item->pItemData->dwQuality == 2) {
        const auto* starter = StarterQuote(item->dwUnitId);
        if (starter && vendor == static_cast<DWORD>(MerchantQuality::NpcClassForMerchant(starter->merchant)))
            return MerchantQuality::kStarterPriceCap;
    }
    return native;
}
// The client and offline server share this ceiling, never a ZoneSlot pointer.
std::atomic<DWORD> marketSaleLimit{0};
DWORD MarketSaleLimit(int depth) {
    if (depth <= 0) return 0;
    if (depth < 40) return 5000 + (depth - 1) * 20000 / 39;
    if (depth < 80) return 25000 + (depth - 40) * 250;
    return 35000;
}
DWORD __stdcall MarketMaxBuy(DWORD nativeLimit, DWORD vendor, DWORD transaction) {
    if (transaction != 1 || !MerchantQuality::IsRandomMerchantNpcClass(static_cast<int>(vendor)))
        return nativeLimit;
    const DWORD limit = marketSaleLimit.load(std::memory_order_acquire);
    return limit ? limit : nativeLimit;
}
// ProjectDiablo+2E84FD: ECX is Npc.txt max buy[difficulty]. Replace only
// that operand; the trampoline compares it to the native adjusted sell value
// at [esp+20h], then reloads EAX. Difficulty also affects base item pricing.
void* originalMarketSaleClamp = nullptr;
__declspec(naked) void MarketSaleClampHook() {
    __asm {
        push dword ptr [ebp + 14h]
        push dword ptr [ebp + 10h]
        push ecx
        call MarketMaxBuy
        mov ecx, eax
        jmp dword ptr [originalMarketSaleClamp]
    }
}
thread_local UnitAny* stockMarketPlayer = nullptr;
thread_local UnitAny* stockMarketNpc = nullptr;
thread_local sgptDataTable* stockMarketTypes = nullptr;
thread_local D2ItemDataTbl* stockMarketBases = nullptr;
struct ScopedMarketStock {
    ScopedMarketStock(UnitAny* player, UnitAny* npc) {
        D2ItemDataTbl* bases = nullptr;
        sgptDataTable* records = nullptr;
        if (player && npc && RewardTables(bases, records)) {
            stockMarketPlayer = player;
            stockMarketNpc = npc;
            stockMarketTypes = records;
            stockMarketBases = bases;
        }
    }
    ~ScopedMarketStock() {
        stockMarketPlayer = nullptr;
        stockMarketNpc = nullptr;
        stockMarketTypes = nullptr;
        stockMarketBases = nullptr;
    }
};
using MarketSetInvPage = void (__stdcall*)(UnitAny*, BYTE);
MarketSetInvPage originalMarketSetInvPage = nullptr;
void* marketFallbackPage = nullptr;
void* marketFallbackPageNext = nullptr;
void* marketAlternateFallbackPage = nullptr;
void* marketAlternateFallbackPageNext = nullptr;
bool MarketMerchantRole(DWORD npcClass, MerchantQuality::Merchant& role) {
    if (npcClass == static_cast<DWORD>(MerchantQuality::NpcClass::Kashya)) {
        role = MerchantQuality::Merchant::Kashya;
        return true;
    }
    return MerchantQuality::RandomMerchantForNpcClass(static_cast<int>(npcClass), role);
}
bool IsCustomMarketRole(MerchantQuality::Merchant role) {
    return role != MerchantQuality::Merchant::Kashya;
}
int MarketTabForStockItem(UnitAny* item,
    MerchantQuality::Merchant role);
bool MarketActive(int area) {
    return area >= 13 && area < 255 && runGame.load(std::memory_order_acquire) &&
        runStage.load(std::memory_order_acquire) == area &&
        zoneSlots[area].configured &&
        zoneSlots[area].kind == Pending::ZoneKind::Merchant && runCleared[area];
}
int MarketStockDepth() {
    const int area = runStage.load(std::memory_order_acquire);
    return area >= 13 && area < 255 ? (std::min)(99, zoneSlots[area].depth) : 0;
}
// Sold-back items can reach native placement outside the stock fill scope.
bool MarketRejectsResale(UnitAny* item) {
    return Readable(item, sizeof(UnitAny)) && item->dwType == UNIT_ITEM &&
        Readable(item->pItemData, sizeof(ItemData)) &&
        MerchantQuality::IsNamedQuality(item->pItemData->dwQuality) &&
        MarketActive(runStage.load(std::memory_order_acquire));
}
BYTE MarketPlacementPage(UnitAny* item, BYTE nativePage) {
    MerchantQuality::Merchant role{};
    if (!stockMarketNpc || !MarketMerchantRole(stockMarketNpc->dwTxtFileNo, role) ||
        !IsCustomMarketRole(role))
        return MarketRejectsResale(item) ? 0xff : nativePage;
    if (UberMarket::constructing) return static_cast<BYTE>(RoguelikeEssences::MarketPage(role));
    const int tab = MarketTabForStockItem(item, role);
    return tab >= 0 && tab <= 3 ? static_cast<BYTE>(tab) : 0xff;
}
void __stdcall MarketSetInvPageHook(UnitAny* item, BYTE page) {
    originalMarketSetInvPage(item, MarketPlacementPage(item, page));
}
// Intercept only the two vendor fallback calls. Ordinary player placement must
// call the untouched D2Common routine, including its native register effects.
__declspec(naked) void MarketFallbackPageHook() {
    __asm {
        push 2
        push esi
        call MarketSetInvPageHook
        jmp dword ptr [marketFallbackPageNext]
    }
}
__declspec(naked) void MarketAlternateFallbackPageHook() {
    __asm {
        push 2
        push esi
        call MarketSetInvPageHook
        jmp dword ptr [marketAlternateFallbackPageNext]
    }
}
using SetUnitStat = void (__stdcall*)(UnitAny*, DWORD, int, WORD);
SetUnitStat setNativeItemStat = nullptr;
BYTE __stdcall MarketStorePageHook(UnitAny* item) {
    if (Readable(item, sizeof(UnitAny)) && item->dwType == UNIT_ITEM) {
        const ItemsTxt* base = D2COMMON_GetItemText(item->dwTxtFileNo);
        if (Readable(base, sizeof(ItemsTxt))) {
            if (MerchantQuality::ForbiddenCode(base->dwcode)) return 0xff;
            if (UberMarket::Price(base->dwcode) && MarketActive(runStage.load(std::memory_order_acquire))) {
                MerchantQuality::Merchant role{};
                if (UberMarket::constructing == base->dwcode && stockMarketNpc &&
                    stockMarketPlayer == runPlayer && MarketMerchantRole(stockMarketNpc->dwTxtFileNo, role)) {
                    if (base->bstackable && D2COMMON_GetUnitStat(item, STAT_AMMOQUANTITY, 0) != 1) {
                        setNativeItemStat(item, STAT_AMMOQUANTITY, 1, 0);
                        if (D2COMMON_GetUnitStat(item, STAT_AMMOQUANTITY, 0) != 1) return 0xff;
                    }
                    return static_cast<BYTE>(RoguelikeEssences::MarketPage(role));
                }
                const auto published = UberMarket::quote.load(std::memory_order_acquire);
                if (published && item->dwUnitId == static_cast<DWORD>(published) &&
                    MarketMerchantRole(static_cast<DWORD>(published >> 32), role))
                    return static_cast<BYTE>(RoguelikeEssences::MarketPage(role));
                return 0xff;
            }
            if (RoguelikeEssences::Mask(base->dwcode) &&
                MarketActive(runStage.load(std::memory_order_acquire))) {
                MerchantQuality::Merchant role{};
                if (stockMarketNpc && MarketMerchantRole(stockMarketNpc->dwTxtFileNo, role)) {
                    // BF080 checks this before placing the item. Reject a malformed
                    // stack while the constructor still owns cleanup.
                    if (stockMarketPlayer == runPlayer &&
                        D2COMMON_GetUnitStat(item, STAT_AMMOQUANTITY, 0) != 1) {
                        setNativeItemStat(item, STAT_AMMOQUANTITY, 1, 0);
                        if (D2COMMON_GetUnitStat(item, STAT_AMMOQUANTITY, 0) != 1) return 0xff;
                    }
                    return static_cast<BYTE>(RoguelikeEssences::MarketPage(role));
                }
                const auto quote = essenceQuoteId.load(std::memory_order_acquire);
                if (quote && item->dwUnitId == static_cast<DWORD>(quote) &&
                    MarketMerchantRole(static_cast<DWORD>(quote >> 32), role))
                    return static_cast<BYTE>(RoguelikeEssences::MarketPage(role));
                return 0xff; // Never sell a player's essence back as a second offer.
            }
        }
    }
    return MarketPlacementPage(item, originalMarketStorePage(item));
}
int MarketCharacterLevel() {
    return Readable(runPlayer, sizeof(UnitAny)) && runPlayer->dwType == UNIT_PLAYER ?
        D2COMMON_GetUnitStat(runPlayer, STAT_LEVEL, 0) : 0;
}
bool RoguelikeMarketVendor(DWORD vendorId) {
    return vendorId == static_cast<DWORD>(MerchantQuality::NpcClass::Kashya) ||
        MerchantQuality::IsRandomMerchantNpcClass(static_cast<int>(vendorId));
}
// The pinned S13 RNG returns values in [lower, upper); upper is exclusive.
__declspec(naked) int __stdcall MarketNativeRandom(DWORD* seed, int lower, int upper) {
    __asm {
        // D2Game uses EDI for its lower bound; preserve the C++ caller's EDI.
        push edi
        mov ecx, [esp + 8]
        mov edi, [esp + 12]
        mov eax, [esp + 16]
        call dword ptr [originalMarketRandom]
        pop edi
        ret 12
    }
}
DWORD* MarketStoreSeed(void* game) {
    const BYTE* bytes = static_cast<const BYTE*>(game);
    if (!Readable(bytes + 0x1D24, sizeof(void*))) return nullptr;
    const BYTE* control = *reinterpret_cast<const BYTE* const*>(bytes + 0x1D24);
    if (!Readable(control, 16)) return nullptr;
    DWORD* seed = reinterpret_cast<DWORD*>(const_cast<BYTE*>(control + 8));
    MEMORY_BASIC_INFORMATION memory{};
    const DWORD protection = VirtualQuery(seed, &memory, sizeof(memory)) ?
        memory.Protect & 0xff : 0;
    return memory.State == MEM_COMMIT &&
        (protection & (PAGE_READWRITE | PAGE_WRITECOPY |
            PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY)) ? seed : nullptr;
}
bool SelectMerchantRoles(void* game,
    std::array<MerchantQuality::Merchant, 3>& selected) {
    DWORD* seed = MarketStoreSeed(game);
    if (!seed || !originalMarketRandom) return false;
    return MerchantQuality::SelectRandomMerchantRoles(
        [seed](int lower, int upper) {
            return MarketNativeRandom(seed, lower, upper);
        }, selected);
}
bool SelectMarketRoles(void* game, const ZoneSlot& zone,
    std::array<MerchantQuality::Merchant, 3>& selected) {
    if (!zone.merchantRoleOverride) {
        if (!SelectMerchantRoles(game, selected)) return false;
        if (zone.absoluteDepth == 2) {
            using MerchantQuality::Merchant;
            // Three distinct random draws always include at least one other trader.
            for (Merchant role : selected) {
                if (role == Merchant::Charsi || role == Merchant::Akara) continue;
                selected = {Merchant::Charsi, Merchant::Akara, role};
                break;
            }
        }
        return true;
    }
    if (!zone.testOnly) return false;
    std::array<MerchantQuality::Merchant, 3> roles{};
    for (unsigned index = 0; index < roles.size(); ++index)
        if (!MerchantQuality::RandomMerchantForNpcClass(
                zone.merchantRoleClasses[index], roles[index]))
            return false;
    selected = roles;
    return true;
}
bool MarketStockCall(void* game, UnitAny* npc) {
    if (!game || game != runGame.load(std::memory_order_acquire) || zoneGame != game ||
        !Readable(npc, sizeof(UnitAny)) ||
        !MerchantQuality::IsRandomMerchantNpcClass(static_cast<int>(npc->dwTxtFileNo)) ||
        !Readable(npc->pPath, sizeof(Path)) ||
        !Readable(npc->pPath->pRoom1, sizeof(Room1)) ||
        !Readable(npc->pPath->pRoom1->pRoom2, sizeof(Room2)) ||
        !Readable(npc->pPath->pRoom1->pRoom2->pLevel, sizeof(Level)))
        return false;
    const int area = npc->pPath->pRoom1->pRoom2->pLevel->dwLevelNo;
    return MarketActive(area);
}
using StockFill = void (__stdcall*)(void*, UnitAny*, UnitAny*, void*);
StockFill originalStockFill = nullptr;
unsigned observedAkaraPerms = 0, observedAkaraPotions = 0;
unsigned filteredAkaraPotions = 0;
bool observedAkaraTrade = false;
// D2Game BEE30: EAX=game, ECX=item code, five callee-cleaned stack args.
__declspec(naked) UnitAny* __stdcall CreateMarketStockItem(
    void* game, UnitAny* npc, DWORD code, int quality, int itemLevel, int stockLevel) {
    __asm {
        push ebx
        mov ebx, [esp + 8]
        mov ecx, [esp + 16]
        push dword ptr [esp + 28]
        push dword ptr [esp + 28]
        push dword ptr [esp + 28]
        push 1
        push dword ptr [esp + 28]
        mov eax, ebx
        call dword ptr [originalStoreItem]
        pop ebx
        ret 24
    }
}
struct MarketEquipmentDiagnostic {
    unsigned attempts = 0;
    DWORD npcClass = 0;
    DWORD playerId = 0;
    int playerClass = -1;
    int playerLevel = 0;
    unsigned page = 255;
    unsigned eligible = 0;
    unsigned rewardEligible = 0;
    unsigned matchingClassBases = 0;
    unsigned pageTypeBases = 0;
    unsigned gridCount = 0;
    unsigned gridWidth = 0;
    unsigned gridHeight = 0;
    bool gridCellsPresent = false;
    unsigned freeCells = 0;
    unsigned placed = 0;
    unsigned totalPlaced = 0;
    unsigned unfillablePage = 255;
    unsigned unfillableFreeCells = 0;
    const char* status = "not_called";
};
MarketEquipmentDiagnostic marketEquipmentDiagnostic;
bool MarketEquipmentFailure(const char* reason) {
    marketEquipmentDiagnostic.status = reason;
    return false;
}
bool MarketGridFreeCells(const Inventory* inventory, unsigned page,
    unsigned& freeCells, UnitAny**& cells) {
    cells = nullptr;
    // S14 inventory grid is indexed by page+2; Monster inventory.txt is 10x10.
    static_assert(sizeof(InventoryStore) == 16, "pinned S14 merchant grid");
    if (!Readable(inventory, sizeof(Inventory)) ||
        inventory->dwStoresCount > 32)
        return MarketEquipmentFailure("invalid_grid_inventory");
    marketEquipmentDiagnostic.gridCount = inventory->dwStoresCount;
    const unsigned index = page + 2;
    if (index >= inventory->dwStoresCount) {
        freeCells = 100;
        return true;
    }
    if (!Readable(inventory->pStores,
            size_t(inventory->dwStoresCount) * sizeof(InventoryStore)))
        return MarketEquipmentFailure("unreadable_grid_stores");
    const InventoryStore& grid = inventory->pStores[index];
    cells = reinterpret_cast<UnitAny**>(grid.pArray);
    marketEquipmentDiagnostic.gridWidth = grid.Width;
    marketEquipmentDiagnostic.gridHeight = grid.Height;
    marketEquipmentDiagnostic.gridCellsPresent = cells != nullptr;
    if (!grid.Width && !grid.Height && !cells) {
        freeCells = 100;
        return true;
    }
    if (grid.Width != 10 || grid.Height != 10 ||
        !Readable(cells, 100 * sizeof(*cells)))
        return MarketEquipmentFailure("invalid_grid_dimensions_or_cells");
    freeCells = 0;
    for (unsigned i = 0; i < 100; ++i)
        if (!cells[i]) ++freeCells;
    return true;
}
// PD2's standalone named constructor, also used by +384740. It saves and
// restores this row's unique bit; it needs neither a map ID nor an event.
using GheedUnique = UnitAny* (__fastcall*)(void*, UnitAny*, int, int, int, int, int);
GheedUnique createGheedUnique = nullptr;
void* originalGheedCopy = nullptr;
void* gheedCopyNext = nullptr;
void* originalGheedCommit = nullptr;
void* destroyGheedItem = nullptr;
__declspec(naked) void __stdcall DiscardGheedItem(void* game, UnitAny* item) {
    __asm {
        push esi
        mov eax, [esp + 8]
        mov esi, [esp + 12]
        call dword ptr [destroyGheedItem]
        pop esi
        ret 8
    }
}
bool GheedUniqueTable(const sgptDataTable* records) {
    return records && records->dwUniqItemsRecs && records->dwUniqItemsRecs <= 32768 &&
        Readable(records->pUniqueItemsTxt, size_t(records->dwUniqItemsRecs) * sizeof(UniqueItemsTxt));
}
UnitAny* __stdcall GheedPurchase(void* game, UnitAny* player, UnitAny* npc,
    UnitAny* stock, DWORD price, WORD transaction) {
    if (npc && stock && npc->dwTxtFileNo != RoguelikeGheed::kVendor && MarketStockCall(game, npc)) {
        const auto* base = D2COMMON_GetItemText(stock->dwTxtFileNo);
        const unsigned expected = base ? UberMarket::Price(base->dwcode) : 0;
        if (expected && (player != runPlayer || transaction || price != expected ||
            !UberMarket::Matches(npc->dwTxtFileNo, stock->dwUnitId) || !stock->pItemData ||
            stock->pItemData->pOwnerInventory != npc->pInventory ||
            (base->bstackable && D2COMMON_GetUnitStat(stock, STAT_AMMOQUANTITY, 0) != 1))) return nullptr;
    }
    if (!npc || npc->dwTxtFileNo != RoguelikeGheed::kVendor ||
        !MarketStockCall(game, npc))
        return reinterpret_cast<UnitAny*>(-1); // ordinary native duplication
    if (player != runPlayer || transaction || price != RoguelikeGheed::kPrice ||
        gheedQuotes.Find(stock->dwUnitId) < 0 || !stock->pItemData ||
        stock->pItemData->pOwnerInventory != npc->pInventory) return nullptr;
    const auto* base = D2COMMON_GetItemText(stock->dwTxtFileNo);
    const auto* records = Tables();
    DWORD* seed = MarketStoreSeed(game);
    const unsigned tiers = RoguelikeGheed::TierCount(MarketStockDepth());
    if (!base || !GheedUniqueTable(records) || !seed || !tiers) return nullptr;
    const DWORD codes[] = {base->dwcode, base->dwubercode, base->dwultracode};
    const DWORD code = codes[tiers == 1 ? 0 : MarketNativeRandom(seed, 0, tiers)];
    const int row = RoguelikeGheed::SelectUnique(records->pUniqueItemsTxt,
        records->dwUniqItemsRecs, code, [seed](int limit) {
            return MarketNativeRandom(seed, 0, limit);
        });
    if (row < 0) return nullptr;
    UnitAny* item = createGheedUnique(game, npc, row, 99, ITEM_MODE_ON_CURSOR, 0, 1);
    if (!item) return nullptr;
    const auto* actual = D2COMMON_GetItemText(item->dwTxtFileNo);
    if (!actual || actual->dwcode != code || !item->pItemData ||
        item->pItemData->dwQuality != 7 || item->pItemData->dwFileIndex != static_cast<DWORD>(row)) {
        DiscardGheedItem(game, item);
        return nullptr;
    }
    D2COMMON_SetItemFlag(item, 0x2000, FALSE);
    D2COMMON_SetItemFlag(item, ITEM_IDENTIFIED, FALSE);
    return item;
}
// BEB06: price and affordability checked; no debit yet. Replace only the
// stock copy. Native code still charges, places, refunds and removes stock.
__declspec(naked) void GheedCopyHook() {
    __asm {
        mov edx, esp
        push dword ptr [edx + 54h]
        push dword ptr [edx + 48h]
        push esi
        push dword ptr [edx + 4Ch]
        push ebp
        push dword ptr [edx + 44h]
        call GheedPurchase
        cmp eax, -1
        je ordinary
        add esp, 4
        jmp dword ptr [gheedCopyNext]
    ordinary:
        jmp dword ptr [originalGheedCopy]
    }
}
void __stdcall CommitGheedPurchase(UnitAny* stock) {
    const int area = runStage.load(std::memory_order_acquire);
    if (!MarketActive(area)) return;
    const int slot = gheedQuotes.Find(stock->dwUnitId);
    AbyssTelemetry::Outcome(AbyssTelemetry::MarketBuy, slot + 1);
    gheedQuotes.Consume(stock->dwUnitId, zoneSlots[area].gheedSold);
    UberMarket::Commit(zoneSlots[area].uberOffer, stock->dwUnitId);
}
// BEC6D is reached only after placement succeeds. [esp+10h] is the
// original offer, still alive before PD2's +385220 removal callback.
__declspec(naked) void GheedCommitHook() {
    __asm {
        push dword ptr [esp + 10h]
        call CommitGheedPurchase
        jmp dword ptr [originalGheedCommit]
    }
}
bool FillMarketRoleStock(void* game, UnitAny* player, UnitAny* npc);
// S14 BF730 and BF810 set trade[0] (ready) unconditionally AFTER the
// void fill callback. BF810 honors trade[7] by resetting the inventory
// before filling again. Only request that reset for a failed initial
// fill, never by inspecting an inventory the player may have bought out.
void RecordMarketFill(void* trade, unsigned totalPlaced, DWORD tick) {
    auto* bytes = static_cast<BYTE*>(trade);
    bytes[7] = totalPlaced ? 0 : 1;
    // Preserve BF2E0's last-fill timestamp for the native refresh timer.
    memcpy(bytes + 8, &tick, sizeof(tick));
}
void __stdcall StockFillHook(void* game, UnitAny* player, UnitAny* npc,
    void* trade) {
    if (!MarketStockCall(game, npc)) {
        originalStockFill(game, player, npc, trade);
        return;
    }
    // All six trading roles use validated codes, qualities and item levels.
    // Never fall back to native random or permanent stock in an owned Market.
    const DWORD tick = GetTickCount();
    if (!Readable(player, sizeof(UnitAny)) || player->dwType != UNIT_PLAYER) {
        RecordMarketFill(trade, 0, tick);
        return;
    }
    ScopedMarketStock marketScope(player, npc);
    const bool filled = FillMarketRoleStock(game, player, npc);
    if (!filled) OutputDebugStringA("Roguelike: merchant role stock fill failed\n");
    const bool ready = npc->dwTxtFileNo == RoguelikeGheed::kVendor ?
        filled : marketEquipmentDiagnostic.totalPlaced != 0;
    RecordMarketFill(trade, ready, tick);
}
// S14 D2Game+12380 applies treasure-class multipliers and Gold Find *after*
// the item constructor. Keep only newly rolled piles until that call returns,
// not the caller's whole output list (which can be null). Nesting is per thread.
using TreasureClassRoll = DWORD (__stdcall*)(void*, UnitAny*, UnitAny*, void*,
    DWORD, DWORD, DWORD, UnitAny**, int*, int);
TreasureClassRoll originalTreasureClassRoll = nullptr;
thread_local std::vector<UnitAny*> pendingNativeGold;
thread_local unsigned treasureClassDepth = 0;
struct GoldRoll { DWORD id; int rolled, paid; };
GoldRoll lastGoldRoll{};
void ScaleNativeGold(UnitAny* item) {
    const int amount = static_cast<int>(D2COMMON_GetUnitStat(item, STAT_GOLD, 0));
    if (amount > 1)
        setNativeItemStat(item, STAT_GOLD, RoguelikeLoot::DroppedGold(amount), 0);
    lastGoldRoll = {item->dwUnitId, amount, static_cast<int>(D2COMMON_GetUnitStat(item, STAT_GOLD, 0))};
}
DWORD __stdcall TreasureClassRollHook(void* game, UnitAny* source, UnitAny* killer,
    void* treasureClass, DWORD level, DWORD quality, DWORD flags,
    UnitAny** items, int* count, int limit) {
    const size_t first = pendingNativeGold.size();
    ++treasureClassDepth;
    const DWORD result = originalTreasureClassRoll(game, source, killer, treasureClass,
        level, quality, flags, items, count, limit);
    --treasureClassDepth;
    while (pendingNativeGold.size() > first) {
        UnitAny* item = pendingNativeGold.back();
        pendingNativeGold.pop_back();
        ScaleNativeGold(item);
    }
    return result;
}
bool UberTristramArena(int level) {
    return level >= 13 && level < 255 && BossZone(zoneSlots[level].kind) &&
        zoneSlots[level].selectedClassId == RoguelikeBosses::kUberTristram;
}
bool ActiveUberTristram(void* game) {
    return game && game == runGame.load(std::memory_order_acquire) &&
        UberTristramArena(runStage.load(std::memory_order_acquire));
}
// S14 uses a gold Harrogath exit for Uber victories and a regular portal
// for Tristram. Our three unlinked choices never target Harrogath.
using EventPortal = UnitAny* (__fastcall*)(void*, UnitAny*, int, int, int, int);
EventPortal originalEventPortal = nullptr;
const BYTE* tristramPortalReturn = nullptr;
UnitAny* __fastcall EventPortalHook(void* game, UnitAny* source, int x, int y,
    int destination, int objectClass) {
    if (destination == 109 && objectClass == 586 && game &&
        game == runGame.load(std::memory_order_acquire)) {
        const int level = runStage.load(std::memory_order_acquire);
        if (level >= 13 && level < 255 && BossZone(zoneSlots[level].kind) &&
            RoguelikeBosses::IsUberEncounterRoot(zoneSlots[level].selectedClassId)) return nullptr;
    }
    if (_ReturnAddress() == tristramPortalReturn && destination == 109 &&
        objectClass == 60 && ActiveUberTristram(game)) return nullptr;
    return originalEventPortal(game, source, x, y, destination, objectClass);
}
Create originalNaturalDrop = nullptr;
UnitAny* __stdcall NaturalDropHook(void* game, Drop* drop, int flags);
bool SuppressTreasureFallenDrop(void* game, Drop* drop);
void* originalMarketCaption = nullptr;
void* marketCaptionContinue = nullptr;
DWORD marketCaptionFirst = 0;
const wchar_t* __fastcall MarketCaption(WORD stockLabel, DWORD record) {
    const DWORD offset = record - marketCaptionFirst;
    if (offset <= 3 * 0x12 && offset % 0x12 == 0 &&
        D2CLIENT_GetUIState(UI_NPCSHOP)) {
        const int area = runStage.load(std::memory_order_acquire);
        UnitAny* player = D2CLIENT_GetPlayerUnit();
        UnitAny* npc = D2CLIENT_GetCurrentInteractingNPC();
        MerchantQuality::Merchant role{};
        if (area >= 13 && area < 255 &&
            runGame.load(std::memory_order_acquire) && PortalArea(player, area) &&
            zoneSlots[area].kind == Pending::ZoneKind::Merchant &&
            Readable(npc, sizeof(UnitAny)) && npc->dwType == UNIT_MONSTER &&
            MerchantQuality::RandomMerchantForNpcClass(npc->dwTxtFileNo, role)) {
            // Trade only sends identified items. Mask the temporary offers
            // on the client as it draws the tab, never in the server inventory.
            if (role == MerchantQuality::Merchant::Gheed && offset == 0 &&
                Readable(npc->pInventory, sizeof(Inventory)) && npc->pInventory->pOwner == npc) {
                for (UnitAny* offer = D2COMMON_GetItemFromInventory(npc->pInventory); offer;
                     offer = D2COMMON_GetNextItemFromInventory(offer)) {
                    if (offer->pItemData && (offer->pItemData->dwFlags & ITEM_IDENTIFIED) &&
                        gheedQuotes.Find(offer->dwUnitId) >= 0)
                        D2COMMON_SetItemFlag(offer, ITEM_IDENTIFIED, FALSE);
                }
            }
            static constexpr const wchar_t* captions[][4] = {
                {L"Wands", L"Staves", L"Daggers", L"Supplies"},
                {L"Armor", L"Weapons", L"Knives", L"Quivers"},
                {L"Jewelry", L"Charms", L"Circlets", L"Class Gear"},
                {L"Wpn Bases", L"Arm Bases", L"Gem/Jewel", L"Runes"},
                {L"Crafting", L"Weapons", L"Armor", L"Jewelry"},
                {L"Gamble", nullptr, nullptr, nullptr},
            };
            if (const wchar_t* label = captions[static_cast<unsigned>(role)][offset / 0x12])
                return label;
        }
    }
    return D2LANG_GetLocaleText(stockLabel);
}
__declspec(naked) void MarketCaptionHook() {
    __asm {
        mov cx, word ptr [esi-6]
        mov edx, esi
        call MarketCaption
        jmp dword ptr [marketCaptionContinue]
    }
}
struct MarketRecruit {
    WORD name = 0;
    WORD padding = 0;
    DWORD seed = 0;
    DWORD hired = 0;
    DWORD available = 1;
};
static_assert(sizeof(MarketRecruit) == 16);
constexpr DWORD kMarketHirePrice = 50000;
struct MarketHireSelection {
    MarketRecruit recruit{};
    int monsterClass = 0;
    unsigned act = 0;
    DWORD variant = 0;
};
using MarketHireRoster = std::array<MarketHireSelection, 13>;
struct MarketHireRecord {
    BYTE reserved[0x10]{};
    MarketRecruit* candidate = nullptr;
};
using HireRow = const BYTE* (__stdcall*)(int, int, int, int);
using HireAct = int (__fastcall*)(int, int, WORD);
using HireInitialize = int (__fastcall*)(int, UnitAny*, DWORD, int, int, BYTE*);
using HireTransaction = void (__stdcall*)(void*, UnitAny*, UnitAny*, unsigned);
HireRow marketHireRow = nullptr;
HireAct marketHireAct = nullptr;
HireInitialize originalMarketHireInitialize = nullptr;
HireTransaction originalMarketHireTransaction = nullptr;
void* originalMarketHireList = nullptr;
void* originalMarketHireLookupCall = nullptr;
void* marketHireLookupContinue = nullptr;
void* originalMarketHireGate = nullptr;
void* marketHireGateAllowed = nullptr;
void* originalMarketHireMenuGate = nullptr;
void* marketHireMenuAllowed = nullptr;
const BYTE* marketHireSend = nullptr;
uintptr_t marketHireServer = 0, marketHireClient = 0;
thread_local const MarketHireSelection* selectedMarketHire = nullptr;
thread_local MarketHireRecord marketHireRecord{};
bool IsMarketKashya(UnitAny* player, UnitAny* npc) {
    const int area = runStage.load(std::memory_order_acquire);
    return area >= 13 && area < 255 && runGame.load(std::memory_order_acquire) &&
        zoneSlots[area].configured && zoneSlots[area].kind == Pending::ZoneKind::Merchant &&
        runCleared[area] && PortalArea(player, area) &&
        Readable(npc, sizeof(UnitAny)) && npc->dwType == UNIT_MONSTER &&
        npc->dwTxtFileNo == static_cast<DWORD>(MerchantQuality::NpcClass::Kashya);
}
bool BuildMarketRecruitRoster(MarketHireRoster& roster) {
    constexpr int sellers[] = {150, 198, 252, 367, 515};
    constexpr int classes[] = {271, 338, 359, 1056, 561};
    constexpr unsigned variants[] = {3, 3, 3, 2, 2};
    unsigned total = 0;
    for (unsigned act = 0; act < std::size(sellers); ++act) {
        const BYTE* row = marketHireRow(1, sellers[act], 0, 0);
        if (!Readable(row, 0x118) || *reinterpret_cast<const int*>(row + 8) != classes[act])
            return false;
        const unsigned first = *reinterpret_cast<const WORD*>(row + 0x114);
        const unsigned last = *reinterpret_cast<const WORD*>(row + 0x116);
        if (!first || first + variants[act] - 1 > last) return false;
        const unsigned start = total;
        // The client receives a name and seed, not a Hireling.txt row ID.
        // Use the same initializer as client and server to pick one seed per variant.
        for (DWORD seed = 1; seed <= 128 && total - start < variants[act]; ++seed) {
            std::array<DWORD, 15> info{};
            if (!originalMarketHireInitialize(1, nullptr, seed, act, 0,
                    reinterpret_cast<BYTE*>(info.data()))) return false;
            if (std::any_of(roster.begin() + start, roster.begin() + total,
                    [&](const auto& entry) { return entry.variant == info[0]; })) continue;
            const WORD name = static_cast<WORD>(first + total - start);
            if (marketHireAct(1, 0, name) != static_cast<int>(act)) return false;
            roster[total++] = {{name, 0, seed, 0, 1}, classes[act], act, info[0]};
        }
        if (total - start != variants[act]) return false;
    }
    return true;
}
// Materialize the same authenticated roster in separate client storage.
// The native 0x4e receiver and resets continue to own their ten stock slots.
std::array<MarketRecruit, 13> clientMarketRecruits{};
bool clientMarketRosterActive = false;
void* marketHireClientBase = nullptr;
void* marketHireClientBaseNext = nullptr;
void* marketHireClientCap = nullptr;
void* marketHireClientCapNext = nullptr;
void* marketHireClientName = nullptr;
void* marketHireClientNameNext = nullptr;
void* marketHireSelectedCheck = nullptr;
void* marketHireSelectedNext = nullptr;
void* marketHireConfirmedCheck = nullptr;
void* marketHireConfirmedNext = nullptr;
void* marketHireInvalidSelection = nullptr;
DWORD* marketHireNpcId = nullptr;
const MarketRecruit* stockClientRecruits = nullptr;
const MarketRecruit* __stdcall PrepareClientMarketRecruits() {
    clientMarketRosterActive = false;
    if (!IsMarketKashya(D2CLIENT_GetPlayerUnit(), D2CLIENT_GetCurrentInteractingNPC()))
        return stockClientRecruits;
    MarketHireRoster roster{};
    if (!BuildMarketRecruitRoster(roster)) return stockClientRecruits;
    for (size_t i = 0; i < roster.size(); ++i) {
        clientMarketRecruits[i] = roster[i].recruit;
        clientMarketRecruits[i].hired = 1; // Client record +8 is the present flag.
    }
    clientMarketRosterActive = true;
    return clientMarketRecruits.data();
}
__declspec(naked) void MarketHireClientBaseHook() {
    __asm {
        pushad
        call PrepareClientMarketRecruits
        mov [esp+28], eax
        popad
        jmp dword ptr [marketHireClientBaseNext]
    }
}
__declspec(naked) void MarketHireClientCapHook() {
    __asm {
        cmp byte ptr [clientMarketRosterActive], 0
        je stock
        cmp ecx, 13
        jmp done
    stock:
        cmp ecx, 10
    done:
        mov [esp+0x18], eax
        jmp dword ptr [marketHireClientCapNext]
    }
}
WORD __fastcall ResolveClientHireName(unsigned recordOffset) {
    const unsigned index = recordOffset / sizeof(MarketRecruit);
    if (clientMarketRosterActive && index < clientMarketRecruits.size() &&
        IsMarketKashya(D2CLIENT_GetPlayerUnit(), D2CLIENT_GetCurrentInteractingNPC()))
        return clientMarketRecruits[index].name;
    return index < 10 ? stockClientRecruits[index].name : 0;
}
__declspec(naked) void MarketHireClientNameHook() {
    __asm {
        pushad
        call ResolveClientHireName
        movzx eax, ax
        mov [esp+20], eax
        popad
        jmp dword ptr [marketHireClientNameNext]
    }
}
__declspec(naked) void MarketHireSelectedHook() {
    __asm {
        cmp byte ptr [clientMarketRosterActive], 0
        je stock
        cmp eax, 13
        jmp done
    stock:
        cmp eax, 10
    done:
        mov ecx, dword ptr [marketHireNpcId]
        mov ecx, [ecx]
        jmp dword ptr [marketHireSelectedNext]
    }
}
__declspec(naked) void MarketHireConfirmedHook() {
    __asm {
        cmp byte ptr [clientMarketRosterActive], 0
        je stock
        cmp eax, 13
        jmp done
    stock:
        cmp eax, 10
    done:
        jae invalid
        jmp dword ptr [marketHireConfirmedNext]
    invalid:
        jmp dword ptr [marketHireInvalidSelection]
    }
}
void SendMarketHirePacket(void* client, BYTE* packet, unsigned packetSize) {
    const BYTE* sender = marketHireSend;
    __asm {
        push packetSize
        push packet
        mov eax, client
        call sender
    }
}
bool __fastcall SendMarketHireList(void* game, UnitAny* npc, void* client) {
    if (!client || game != runGame.load(std::memory_order_acquire) ||
        !IsMarketKashya(runPlayer, npc) || !runPlayer->pPlayerData ||
        runPlayer->pPlayerData->pClient != client) return false;
    MarketHireRoster roster{};
    if (!BuildMarketRecruitRoster(roster)) return false;
    BYTE reset = 0x4f;
    SendMarketHirePacket(client, &reset, 1);
    for (const auto& entry : roster) {
        BYTE packet[7] = {0x4e};
        memcpy(packet + 1, &entry.recruit.name, sizeof(WORD));
        memcpy(packet + 3, &entry.recruit.seed, sizeof(DWORD));
        SendMarketHirePacket(client, packet, sizeof(packet));
    }
    return true;
}
__declspec(naked) void MarketHireListHook() {
    __asm {
        // The native list also initializes the vendor's persistent roster,
        // which the post-hire cleanup still reads.
        push eax
        push dword ptr [esp+12]
        push dword ptr [esp+12]
        call dword ptr [originalMarketHireList]
        pop edx
        mov ecx, [esp+4]
        push dword ptr [esp+8]
        call SendMarketHireList
        ret 8
    }
}
void __stdcall MarketHireTransactionHook(void* game, UnitAny* player, UnitAny* npc,
    unsigned name) {
    if (game != runGame.load(std::memory_order_acquire) || player != runPlayer ||
        !IsMarketKashya(player, npc))
        return originalMarketHireTransaction(game, player, npc, name);
    MarketHireRoster roster{};
    if (!BuildMarketRecruitRoster(roster))
        return originalMarketHireTransaction(game, player, npc, name);
    for (auto& entry : roster) {
        if (entry.recruit.name != static_cast<WORD>(name)) continue;
        selectedMarketHire = &entry;
        marketHireRecord.candidate = &entry.recruit;
        originalMarketHireTransaction(game, player, npc, name);
        marketHireRecord.candidate = nullptr;
        selectedMarketHire = nullptr;
        return;
    }
}
bool __fastcall OverrideMarketHireLookup(int* first, int* last, int* monsterClass,
    MarketHireRecord** record) {
    if (!selectedMarketHire) return false;
    *record = &marketHireRecord;
    *first = *last = selectedMarketHire->recruit.name;
    *monsterClass = selectedMarketHire->monsterClass;
    return true;
}
__declspec(naked) void MarketHireLookupHook() {
    __asm {
        push eax
        // Detours jumps from the callsite; no native call return is on the stack.
        lea ecx, [esp+0x1c]
        push ecx
        push ebx
        mov ecx, edi
        mov edx, esi
        call OverrideMarketHireLookup
        test al, al
        pop eax
        jz stock
        add esp, 4
        mov eax, 1
        jmp dword ptr [marketHireLookupContinue]
    stock:
        jmp dword ptr [originalMarketHireLookupCall]
    }
}
bool __stdcall IsSelectedMarketHire() {
    return selectedMarketHire != nullptr;
}
__declspec(naked) void MarketHireGateHook() {
    __asm {
        pushad
        call IsSelectedMarketHire
        test al, al
        popad
        jz stock
        jmp dword ptr [marketHireGateAllowed]
    stock:
        jmp dword ptr [originalMarketHireGate]
    }
}
bool __fastcall IsClientMarketHireMenu(UnitAny* npc) {
    return IsMarketKashya(D2CLIENT_GetPlayerUnit(), npc);
}
__declspec(naked) void MarketHireMenuGateHook() {
    __asm {
        pushad
        mov ecx, ebp
        call IsClientMarketHireMenu
        test al, al
        popad
        jz stock
        jmp dword ptr [marketHireMenuAllowed]
    stock:
        jmp dword ptr [originalMarketHireMenuGate]
    }
}
int __fastcall MarketHireInitializeHook(int expansion, UnitAny* player, DWORD seed,
    int act, int difficulty, BYTE* info) {
    const auto caller = reinterpret_cast<uintptr_t>(_ReturnAddress());
    const int result = originalMarketHireInitialize(expansion, player, seed, act, difficulty, info);
    const bool server = caller == marketHireServer + 0xC16DD && selectedMarketHire;
    const bool client = (caller == marketHireClient + 0x496D8 ||
        caller == marketHireClient + 0x4EFAD) &&
        IsMarketKashya(player, D2CLIENT_GetCurrentInteractingNPC());
    if (result && (server || client) && act >= 0 && act < 5)
        *reinterpret_cast<DWORD*>(info + 0x14) = kMarketHirePrice;
    return result;
}
bool BindMarketHire(void* server, void* client, HMODULE common) {
    auto* image = static_cast<BYTE*>(server);
    const auto matches = [image](DWORD rva, auto const& bytes) {
        return image && Readable(image + rva, sizeof(bytes)) &&
            memcmp(image + rva, bytes, sizeof(bytes)) == 0;
    };
    const BYTE list[] = {0x83,0xec,0x10,0x55,0x8b,0x6c,0x24,0x1c,0x57,0x8b,0xf8};
    const BYTE transaction[] = {0x83,0xec,0x5c,0x53,0x55,0x8b,0x6c,0x24,0x6c,0x56,0x57};
    const BYTE lookup[] = {0xe8,0x8e,0xb1,0xff,0xff,0x66,0x8b,0x54,0x24,0x7c};
    const BYTE gate[] = {0x83,0xff,0x08,0x7d,0x5f};
    const BYTE menuGate[] = {0x83,0xf8,0x08,0x7c,0x05,0xe8,0xc3,0xfb,0xff,0xff};
    auto* clientImage = static_cast<BYTE*>(client);
    const DWORD stock = reinterpret_cast<DWORD>(clientImage) + 0x11967D;
    const BYTE baseCode[] = {0xb8};
    const BYTE capCode[] = {0x83,0xf9,0x0a,0x89,0x44,0x24,0x18};
    const BYTE nameCode[] = {0x0f,0xb7,0x91};
    const auto referencesStock = [stock](const BYTE* site, const BYTE* prefix, size_t count) {
        return Readable(site, count + sizeof(stock)) && !memcmp(site, prefix, count) &&
            !memcmp(site + count, &stock, sizeof(stock));
    };
    if (!clientImage || !referencesStock(clientImage + 0x49679, baseCode, sizeof(baseCode)) ||
        !referencesStock(clientImage + 0x46C12, nameCode, sizeof(nameCode)) ||
        !Readable(clientImage + 0x49BBA, sizeof(capCode)) ||
        memcmp(clientImage + 0x49BBA, capCode, sizeof(capCode))) return false;
    stockClientRecruits = reinterpret_cast<const MarketRecruit*>(stock);
    marketHireClientBase = clientImage + 0x49679;
    marketHireClientBaseNext = clientImage + 0x4967E;
    marketHireClientCap = clientImage + 0x49BBA;
    marketHireClientCapNext = clientImage + 0x49BC1;
    marketHireClientName = clientImage + 0x46C12;
    marketHireClientNameNext = clientImage + 0x46C19;
    const BYTE selectedCode[] = {0x83,0xf8,0x0a,0x8b,0x0d};
    const BYTE confirmedCode[] = {0x83,0xf8,0x0a,0x73,0x6a};
    const DWORD npcIdSlot = reinterpret_cast<DWORD>(clientImage) + 0x11971D;
    const BYTE* selected = clientImage + 0x4787E;
    const BYTE* confirmed = clientImage + 0x478A0;
    if (!Readable(selected, sizeof(selectedCode) + sizeof(npcIdSlot)) ||
        memcmp(selected, selectedCode, sizeof(selectedCode)) ||
        memcmp(selected + sizeof(selectedCode), &npcIdSlot, sizeof(npcIdSlot)) ||
        !Readable(confirmed, sizeof(confirmedCode)) ||
        memcmp(confirmed, confirmedCode, sizeof(confirmedCode))) return false;
    marketHireNpcId = reinterpret_cast<DWORD*>(npcIdSlot);
    marketHireSelectedCheck = clientImage + 0x4787E;
    marketHireSelectedNext = clientImage + 0x47887;
    marketHireConfirmedCheck = clientImage + 0x478A0;
    marketHireConfirmedNext = clientImage + 0x478A5;
    marketHireInvalidSelection = clientImage + 0x4790F;
    auto* menu = client ? static_cast<BYTE*>(client) + 0x4A643 : nullptr;
    if (!Readable(menu, sizeof(menuGate)) || memcmp(menu, menuGate, sizeof(menuGate)))
        return false;
    const BYTE send[] = {0x53,0x55,0x8b,0x6c,0x24,0x10,0x56,0x8b,0xf0};
    if (!matches(0xBD330, list) || !matches(0xC1510, transaction) ||
        !matches(0xC163D, lookup) || !matches(0xC1576, gate) ||
        !matches(0x8A3E0, send)) return false;
    marketHireServer = reinterpret_cast<uintptr_t>(server);
    marketHireClient = reinterpret_cast<uintptr_t>(client);
    marketHireRow = reinterpret_cast<HireRow>(GetProcAddress(common, MAKEINTRESOURCEA(10427)));
    marketHireAct = reinterpret_cast<HireAct>(GetProcAddress(common, MAKEINTRESOURCEA(10988)));
    originalMarketHireInitialize = reinterpret_cast<HireInitialize>(
        GetProcAddress(common, MAKEINTRESOURCEA(10458)));
    originalMarketHireTransaction = reinterpret_cast<HireTransaction>(image + 0xC1510);
    originalMarketHireList = image + 0xBD330;
    originalMarketHireLookupCall = image + 0xC163D;
    marketHireLookupContinue = image + 0xC1642;
    originalMarketHireGate = image + 0xC1576;
    marketHireGateAllowed = image + 0xC15DA;
    originalMarketHireMenuGate = menu;
    marketHireMenuAllowed = menu + 5;
    marketHireSend = image + 0x8A3E0;
    return marketHireRow && marketHireAct && originalMarketHireInitialize;
}
bool InstallChoiceNames(std::string& error) {
    if (unitNameInstalled) return true;
    if (!LabProfile::VerifyClient(error) || !LabProfile::VerifyServer(error) ||
        !LabProfile::VerifyCommon(error) || !LabProfile::VerifyMod(error)) return false;
    HMODULE common = GetModuleHandleA("D2Common.dll");
    BYTE* commonImage = reinterpret_cast<BYTE*>(common);
    FARPROC itemStatSetter = common ?
        GetProcAddress(common, MAKEINTRESOURCEA(10887)) : nullptr;
    if (!commonImage || !itemStatSetter ||
        itemStatSetter != reinterpret_cast<FARPROC>(commonImage + 0x3A740)) {
        error = "unexpected pinned native item stat setter";
        return false;
    }
    setNativeItemStat = reinterpret_cast<SetUnitStat>(itemStatSetter);
    BYTE* client = reinterpret_cast<BYTE*>(GetModuleHandleA("D2Client.dll"));
    // S14's packed Gheed row is Talk, Trade, Gamble, then implicit Cancel.
    // Trade serves the five special offers; other gamblers have separate rows.
    static_assert(sizeof(NPCMenu) == 39);
    auto* gheedMenu = reinterpret_cast<NPCMenu*>(client + 0xF3CB1);
    if (!Readable(gheedMenu, sizeof(*gheedMenu)) ||
        gheedMenu->dwNPCClassId != RoguelikeGheed::kVendor ||
        gheedMenu->dwEntryAmount != 4 || gheedMenu->wEntryId1 != 0x0D35 ||
        gheedMenu->wEntryId2 != 0x0D44 || gheedMenu->wEntryId3 != 0x0D46 ||
        gheedMenu->dwEntryFunc2 != reinterpret_cast<DWORD>(client + 0x4AEE0) ||
        gheedMenu->dwEntryFunc3 != reinterpret_cast<DWORD>(client + 0x4ABE0)) {
        error = "unrecognized pinned S14 Gheed menu";
        return false;
    }
    if (!BindMarketHire(GetModuleHandleA("D2Game.dll"), client, common)) {
        error = "unrecognized native market hire bindings";
        return false;
    }
    const BYTE captionSignature[] = {0x66,0x8b,0x4e,0xfa,0xe8,0x4d,0x73,0xf7,0xff,0x8b,0xd8};
    BYTE* caption = client ? client + 0x95E96 : nullptr;
    if (!Readable(caption, sizeof(captionSignature)) ||
        memcmp(caption, captionSignature, sizeof(captionSignature))) {
        error = "unrecognized market tab caption callsite";
        return false;
    }
    originalMarketCaption = caption;
    marketCaptionContinue = caption + 9;
    marketCaptionFirst = reinterpret_cast<DWORD>(client) + 0xE1186;
    const BYTE signature[] = {0x83,0xec,0x08,0x56,0x8b,0xf0,0x85,0xf6};
    BYTE* gameImage = reinterpret_cast<BYTE*>(GetModuleHandleA("D2Game.dll"));
    const BYTE randomSignature[] = {
        0x56,0x8b,0xf0,0x3b,0xf7,0x7f,0x04,0x8b,0xc7,0x5e,0xc3};
    if (!gameImage ||
        !Readable(gameImage + 0x1780, sizeof(randomSignature)) ||
        memcmp(gameImage + 0x1780, randomSignature, sizeof(randomSignature))) {
        error = "unrecognized pinned S13 market RNG";
        return false;
    }
    originalMarketRandom = gameImage + 0x1780;
    // S14 D2Game BF080 calls the D2Common 11075 store-page getter.
    // The getter reads the compiled item type's page at offset 0x22.
    const BYTE pageGetterPrefix[] = {
        0x8b,0x44,0x24,0x04,0x85,0xc0,0x74,0x36,0x83,0x38,0x04};
    const BYTE pageCall[] = {0x56,0xe8,0xae,0xbb,0xf4,0xff,0x3c,0xff};
    FARPROC pageGetter = GetProcAddress(common, MAKEINTRESOURCEA(11075));
    DWORD pageImport = 0;
    if (!pageGetter ||
        pageGetter != reinterpret_cast<FARPROC>(commonImage + 0x234A0) ||
        !Readable(reinterpret_cast<const BYTE*>(pageGetter),
            sizeof(pageGetterPrefix)) ||
        memcmp(reinterpret_cast<const BYTE*>(pageGetter),
            pageGetterPrefix, sizeof(pageGetterPrefix)) ||
        !Readable(gameImage + 0xBF080, sizeof(pageCall)) ||
        memcmp(gameImage + 0xBF080, pageCall, sizeof(pageCall)) ||
        !Readable(gameImage + 0xF880C, sizeof(pageImport))) {
        error = "unrecognized pinned S14 merchant store-page getter";
        return false;
    }
    memcpy(&pageImport, gameImage + 0xF880C, sizeof(pageImport));
    if (pageImport != static_cast<DWORD>(reinterpret_cast<uintptr_t>(pageGetter))) {
        error = "pinned S14 merchant store-page import changed";
        return false;
    }
    originalMarketStorePage = reinterpret_cast<MarketStorePage>(pageGetter);
    const BYTE priceEntry[] = {0x55,0x8b,0xec,0x83,0xe4,0xf8,0x51,0x56,0x8b,0x75,0x08};
    BYTE* pricing = reinterpret_cast<BYTE*>(GetModuleHandleA("ProjectDiablo.dll"));
    const BYTE* priceCall = commonImage + 0x29D7D;
    DWORD relative = 0;
    if (Readable(priceCall, 5)) memcpy(&relative, priceCall + 1, sizeof(relative));
    if (!pricing || !relative || *priceCall != 0xe8 ||
        reinterpret_cast<uintptr_t>(priceCall + 5) + relative != reinterpret_cast<uintptr_t>(pricing + 0x3A3CE0) ||
        !Readable(pricing + 0x385090, sizeof(priceEntry)) ||
        memcmp(pricing + 0x385090, priceEntry, sizeof(priceEntry))) {
        error = "unrecognized pinned S14 transaction price routine";
        return false;
    }
    const BYTE factory[] = {0x55,0x8b,0xec,0x81,0xec,0xb8,0,0,0};
    const BYTE factoryEnd[] = {0x8b,0xe5,0x5d,0xc2,0x14,0};
    const BYTE duplicate[] = {0x6a,1,0x89,0x44,0x24,0x2c,0x8b,0x44,0x24,0x44,
        0x56,0xe8,0xd0,0x1c,0xf5,0xff,0x8b,0xf8,0x85,0xff};
    const BYTE placed[] = {0x0f,0xb7,0x44,0x24,0x50,0x50,0x8b,0x44,0x24,0x4c,
        0x55,0x50,0x8b,0x44,0x24,0x1c,0x8b,0xce};
    const BYTE discard[] = {0x53,0x57,0x8b,0xf8,0x56,0xbb};
    const auto matchesGheed = [](const BYTE* address, const auto& bytes) {
        return Readable(address, sizeof(bytes)) && !memcmp(address, bytes, sizeof(bytes));
    };
    if (!matchesGheed(pricing + 0x384240, factory) ||
        !matchesGheed(pricing + 0x384439, factoryEnd) ||
        !matchesGheed(gameImage + 0xBEB00, duplicate) ||
        !matchesGheed(gameImage + 0xBEC6D, placed) ||
        !matchesGheed(gameImage + 0xEE70, discard)) {
        error = "unrecognized pinned S14 Gheed purchase path";
        return false;
    }
    createGheedUnique = reinterpret_cast<GheedUnique>(pricing + 0x384240);
    originalGheedCopy = gameImage + 0xBEB06;
    gheedCopyNext = gameImage + 0xBEB10;
    originalGheedCommit = gameImage + 0xBEC6D;
    destroyGheedItem = gameImage + 0xEE70;
    const BYTE portalEntry[] = {0x55,0x8b,0xec,0x83,0xec,0x24};
    const BYTE tristramCall[] = {0x6a,0x3c,0x6a,0x6d,0x8b,0x4a,0x2c,0x0f,
        0xb7,0x41,0x06,0x50,0x0f,0xb7,0x41,0x02,0x8b,0x0f,0x50,0xe8,0x12,0x2b,0x01,0x00};
    if (!Readable(pricing + 0x38A370, sizeof(portalEntry)) ||
        memcmp(pricing + 0x38A370, portalEntry, sizeof(portalEntry)) ||
        !Readable(pricing + 0x377846, sizeof(tristramCall)) ||
        memcmp(pricing + 0x377846, tristramCall, sizeof(tristramCall))) {
        error = "unrecognized pinned S14 Uber Tristram portal";
        return false;
    }
    originalEventPortal = reinterpret_cast<EventPortal>(pricing + 0x38A370);
    tristramPortalReturn = pricing + 0x377846 + sizeof(tristramCall);
    const BYTE saleClamp[] = {
        0x8b,0x44,0x24,0x2c,0x8b,0x4d,0x08,0x8b,0x4c,0x88,0x40,
        0x3b,0x4c,0x24,0x20,0x8b,0x45,0x14,0x0f,0x4d,0x4c,0x24,0x20,
        0x83,0xf8,0x01,0x75,0x0e,0x85,0xc9,0x0f,0x4f,0xc1};
    if (!Readable(pricing + 0x2E84F2, sizeof(saleClamp)) ||
        memcmp(pricing + 0x2E84F2, saleClamp, sizeof(saleClamp))) {
        error = "unrecognized pinned S14 NPC sale ceiling";
        return false;
    }
    originalMarketSaleClamp = pricing + 0x2E84FD;
    originalMarketPrice = reinterpret_cast<MarketPrice>(pricing + 0x385090);
    const BYTE setterPrefix[] = {
        0x8b,0x44,0x24,0x04,0x85,0xc0,0x74,0x13,0x83,0x38,0x04};
    const BYTE fallbackCall[] = {
        0x6a,0x02,0x56,0xe8,0x36,0xb8,0xf4,0xff};
    const BYTE alternateFallbackCall[] = {
        0x6a,0x02,0x56,0xe8,0x8b,0xac,0xf4,0xff};
    FARPROC pageSetter = GetProcAddress(common, MAKEINTRESOURCEA(10012));
    DWORD setterImport = 0;
    if (!pageSetter ||
        pageSetter != reinterpret_cast<FARPROC>(commonImage + 0x237A0) ||
        !Readable(reinterpret_cast<const BYTE*>(pageSetter),
            sizeof(setterPrefix)) ||
        memcmp(reinterpret_cast<const BYTE*>(pageSetter),
            setterPrefix, sizeof(setterPrefix)) ||
        !Readable(gameImage + 0xBF0F0, sizeof(fallbackCall)) ||
        !Readable(gameImage + 0xBFC9B, sizeof(alternateFallbackCall)) ||
        memcmp(gameImage + 0xBFC9B, alternateFallbackCall, sizeof(alternateFallbackCall)) ||
        memcmp(gameImage + 0xBF0F0, fallbackCall, sizeof(fallbackCall)) ||
        !Readable(gameImage + 0xF8608, sizeof(setterImport))) {
        error = "unrecognized pinned S14 merchant fallback page setter";
        return false;
    }
    memcpy(&setterImport, gameImage + 0xF8608, sizeof(setterImport));
    if (setterImport != static_cast<DWORD>(reinterpret_cast<uintptr_t>(pageSetter))) {
        error = "pinned S14 merchant page setter import changed";
        return false;
    }
    originalMarketSetInvPage = reinterpret_cast<MarketSetInvPage>(pageSetter);
    marketFallbackPage = gameImage + 0xBF0F0;
    marketFallbackPageNext = gameImage + 0xBF0F8;
    marketAlternateFallbackPage = gameImage + 0xBFC9B;
    marketAlternateFallbackPageNext = gameImage + 0xBFCA3;
    const BYTE constructor[] = {0x83,0xec,0x08,0x56,0x57,0x8b,0xf8,0x85,0xff};
    if (!Readable(gameImage + 0xBEE30, sizeof(constructor)) ||
        memcmp(gameImage + 0xBEE30, constructor, sizeof(constructor))) {
        error = "unrecognized pinned S13 store item constructor"; return false;
    }
    originalStoreItem = gameImage + 0xBEE30;
    BYTE* naturalDrop = gameImage + 0x11490;
    const BYTE naturalPrefix[] = {
        0x55,0x8b,0x6c,0x24,0x0c,0x57,0x8b,0x7c,0x24,0x0c,0x8b,0x47,0x70};
    if (!Readable(naturalDrop, sizeof(naturalPrefix)) ||
        memcmp(naturalDrop, naturalPrefix, sizeof(naturalPrefix))) {
        error = "unrecognized pinned S13 natural item constructor"; return false;
    }
    originalNaturalDrop = reinterpret_cast<Create>(naturalDrop);
    const BYTE rollPrefix[] = {0x55,0x8b,0xec,0x83,0xe4,0xf8,0x81,0xec,
        0x2c,0x05,0x00,0x00,0x8b,0x55,0x14,0x85,0xd2};
    const BYTE rollReturn[] = {0x5f,0x5e,0x5b,0x8b,0xe5,0x5d,0xc2,0x28,0x00};
    if (!Readable(gameImage + 0x12380, sizeof(rollPrefix)) ||
        memcmp(gameImage + 0x12380, rollPrefix, sizeof(rollPrefix)) ||
        !Readable(gameImage + 0x12AC2, sizeof(rollReturn)) ||
        memcmp(gameImage + 0x12AC2, rollReturn, sizeof(rollReturn))) {
        error = "unrecognized pinned S14 treasure-class roll"; return false;
    }
    originalTreasureClassRoll = reinterpret_cast<TreasureClassRoll>(gameImage + 0x12380);
    BYTE* filler = gameImage + 0xBF2E0;
    const BYTE fillPrefix[] = {0x83,0xec,0x20,0x53,0x55,0x8b,0x6c,0x24,0x2c};
    if (!Readable(filler, sizeof(fillPrefix)) ||
        memcmp(filler, fillPrefix, sizeof(fillPrefix))) {
        error = "unrecognized pinned S13 stock filler"; return false;
    }
    originalStockFill = reinterpret_cast<StockFill>(filler);
    BYTE* getter = client ? client + 0xA5D90 : nullptr;
    BYTE* hover = client ? client + 0xC1085 : nullptr;
    BYTE* entryBanner = client ? client + 0xBF0D0 : nullptr;
    const BYTE entryPrefix[] = {0x81,0xec,0x28,0x01,0x00,0x00,0x85,0xc0,0x56,0x74,0x0a};
    DWORD bannerPlayer = 0;
    if (Readable(entryBanner, 5 + sizeof(entryPrefix)))
        memcpy(&bannerPlayer, entryBanner + 1, sizeof(bannerPlayer));
    if (bannerPlayer == reinterpret_cast<DWORD>(client) + 0x11BBFC &&
        entryBanner[0] == 0xa1 && !memcmp(entryBanner + 5, entryPrefix, sizeof(entryPrefix)) &&
        D2WIN_SetTextSize && D2WIN_GetTextWidthFileNo && D2WIN_DrawText)
        originalEntryBanner = reinterpret_cast<EntryBanner>(entryBanner);
    else
        OutputDebugStringA("Roguelike: pinned entry banner unavailable; preserving stock drawing.\n");
    const BYTE before[] = {0x8b,0x4d,0x14,0x0f,0xb6,0x71,0x04};
    const BYTE call[] = {0xe8,0xb6,0xd1,0xff,0xff};
    const BYTE after[] = {0x8b,0xd0,0x8d,0x8c,0x24,0x98,0x01,0x00,0x00};
    if (!getter || !Readable(getter, sizeof(signature)) ||
        memcmp(getter, signature, sizeof(signature))) {
        error = "unrecognized pinned S13 client unit-name getter"; return false;
    }
    if (!hover || !Readable(hover - sizeof(before),
            sizeof(before) + sizeof(call) + sizeof(after))) {
        error = "pinned S13 client hover callsite unreadable"; return false;
    }
    if (memcmp(hover - sizeof(before), before, sizeof(before))) {
        error = "pinned S13 client hover preceding bytes changed"; return false;
    }
    // Other pinned offline runtime hooks can rewrite this relative call.
    // Preserve its existing target through Detours' trampoline on fallthrough.
    const BYTE* destination = hover + sizeof(call) +
        *reinterpret_cast<const int32_t*>(hover + 1);
    MEMORY_BASIC_INFORMATION target{};
    const DWORD protection = VirtualQuery(destination, &target, sizeof(target))
        ? target.Protect & 0xff : 0;
    if (hover[0] != 0xe8 || target.State != MEM_COMMIT ||
        (protection != PAGE_EXECUTE && protection != PAGE_EXECUTE_READ &&
         protection != PAGE_EXECUTE_READWRITE && protection != PAGE_EXECUTE_WRITECOPY)) {
        error = "unrecognized pinned S13 client portal hover call target"; return false;
    }
    if (memcmp(hover + sizeof(call), after, sizeof(after))) {
        error = "pinned S13 client hover following bytes changed"; return false;
    }
    originalHoverCall = hover;
    hoverAfterCall = hover + sizeof(call);
    originalUnitName = getter;
    if (DetourTransactionBegin() != NO_ERROR) {
        error = "cannot begin client name detour"; return false;
    }
    if (DetourUpdateThread(GetCurrentThread()) != NO_ERROR) {
        DetourTransactionAbort();
        error = "cannot update current thread for name detour"; return false;
    }
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (snapshot == INVALID_HANDLE_VALUE) {
        DetourTransactionAbort();
        error = "cannot enumerate threads for name detour"; return false;
    }
    std::array<HANDLE, 1024> threads{};
    size_t used = 0;
    THREADENTRY32 entry{}; entry.dwSize = sizeof(entry);
    bool ok = Thread32First(snapshot, &entry) != 0;
    const DWORD process = GetCurrentProcessId(), current = GetCurrentThreadId();
    do {
        if (!ok) break;
        if (entry.th32OwnerProcessID != process || entry.th32ThreadID == current) continue;
        if (used == threads.size()) { ok = false; break; }
        HANDLE thread = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT |
            THREAD_SET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, entry.th32ThreadID);
        if (!thread) { ok = false; break; }
        if (GetProcessIdOfThread(thread) != process || DetourUpdateThread(thread) != NO_ERROR) {
            CloseHandle(thread); ok = false; break;
        }
        threads[used++] = thread;
    } while (Thread32Next(snapshot, &entry));
    const DWORD endError = GetLastError();
    CloseHandle(snapshot);
    if (!ok || endError != ERROR_NO_MORE_FILES ||
        DetourAttach(&originalUnitName, reinterpret_cast<void*>(UnitNameHook)) != NO_ERROR ||
        DetourAttach(&originalMarketCaption, reinterpret_cast<void*>(MarketCaptionHook)) != NO_ERROR ||
        DetourAttach(&originalMarketHireList, reinterpret_cast<void*>(MarketHireListHook)) != NO_ERROR ||
        DetourAttach(&originalMarketHireLookupCall, reinterpret_cast<void*>(MarketHireLookupHook)) != NO_ERROR ||
        DetourAttach(&originalMarketHireGate, reinterpret_cast<void*>(MarketHireGateHook)) != NO_ERROR ||
        DetourAttach(&originalMarketHireMenuGate, reinterpret_cast<void*>(MarketHireMenuGateHook)) != NO_ERROR ||
        DetourAttach(&marketHireClientBase, reinterpret_cast<void*>(MarketHireClientBaseHook)) != NO_ERROR ||
        DetourAttach(&marketHireClientCap, reinterpret_cast<void*>(MarketHireClientCapHook)) != NO_ERROR ||
        DetourAttach(&marketHireClientName, reinterpret_cast<void*>(MarketHireClientNameHook)) != NO_ERROR ||
        DetourAttach(&marketHireSelectedCheck, reinterpret_cast<void*>(MarketHireSelectedHook)) != NO_ERROR ||
        DetourAttach(&marketHireConfirmedCheck, reinterpret_cast<void*>(MarketHireConfirmedHook)) != NO_ERROR ||
        DetourAttach(reinterpret_cast<void**>(&originalMarketHireTransaction),
            reinterpret_cast<void*>(MarketHireTransactionHook)) != NO_ERROR ||
        DetourAttach(reinterpret_cast<void**>(&originalMarketHireInitialize),
            reinterpret_cast<void*>(MarketHireInitializeHook)) != NO_ERROR ||
        (originalEntryBanner && DetourAttach(reinterpret_cast<void**>(&originalEntryBanner),
            reinterpret_cast<void*>(AbyssEntryBanner)) != NO_ERROR) ||
        DetourAttach(&originalHoverCall, reinterpret_cast<void*>(PortalHoverHook)) != NO_ERROR ||
        DetourAttach(reinterpret_cast<void**>(&originalTreasureClassRoll),
            reinterpret_cast<void*>(TreasureClassRollHook)) != NO_ERROR ||
        DetourAttach(reinterpret_cast<void**>(&originalEventPortal),
            reinterpret_cast<void*>(EventPortalHook)) != NO_ERROR ||
        DetourAttach(reinterpret_cast<void**>(&originalNaturalDrop),
            reinterpret_cast<void*>(NaturalDropHook)) != NO_ERROR ||
        !AttachAutomapOptions(client) ||
        !AttachMapShrineClear() ||
        !AttachArmoryRackOperators(gameImage) ||
        !AttachEvilUrnOperator(gameImage) ||
        !AttachImbueAltarOperator(gameImage) ||
        !AttachMalusOperator(gameImage) ||
        !AttachTreasureTowerCasts(gameImage, client) ||
        DetourAttach(&originalGheedCopy, reinterpret_cast<void*>(GheedCopyHook)) != NO_ERROR ||
        DetourAttach(&originalGheedCommit, reinterpret_cast<void*>(GheedCommitHook)) != NO_ERROR ||
        DetourAttach(reinterpret_cast<void**>(&originalMarketPrice), reinterpret_cast<void*>(MarketPriceHook)) != NO_ERROR ||
        DetourAttach(&originalMarketSaleClamp, reinterpret_cast<void*>(MarketSaleClampHook)) != NO_ERROR ||
        DetourAttach(reinterpret_cast<void**>(&originalMarketStorePage),
            reinterpret_cast<void*>(MarketStorePageHook)) != NO_ERROR ||
        DetourAttach(&marketFallbackPage,
            reinterpret_cast<void*>(MarketFallbackPageHook)) != NO_ERROR ||
        DetourAttach(&marketAlternateFallbackPage,
            reinterpret_cast<void*>(MarketAlternateFallbackPageHook)) != NO_ERROR ||
        DetourAttach(reinterpret_cast<void**>(&originalStockFill),
            reinterpret_cast<void*>(StockFillHook)) != NO_ERROR) {
        DetourTransactionAbort();
        for (size_t i = 0; i < used; ++i) CloseHandle(threads[i]);
        originalUnitName = nullptr;
        originalHoverCall = nullptr;
        originalStoreItem = nullptr;
        originalTreasureClassRoll = nullptr;
        originalNaturalDrop = nullptr;
        originalStockFill = nullptr;
        originalMarketPrice = nullptr;
        originalMarketSaleClamp = nullptr;
        originalMarketStorePage = nullptr;
        originalMarketSetInvPage = nullptr;
        error = "cannot attach pinned client, drop, and market detours"; return false;
    }
    const LONG committed = DetourTransactionCommit();
    for (size_t i = 0; i < used; ++i) CloseHandle(threads[i]);
    if (committed != NO_ERROR) {
        originalUnitName = nullptr;
        originalHoverCall = nullptr;
        originalStoreItem = nullptr;
        originalTreasureClassRoll = nullptr;
        originalNaturalDrop = nullptr;
        originalStockFill = nullptr;
        originalMarketPrice = nullptr;
        originalMarketSaleClamp = nullptr;
        originalMarketStorePage = nullptr;
        originalMarketSetInvPage = nullptr;
        error = "cannot commit pinned client, drop, and market detours"; return false;
    }
    gheedMenu->dwEntryAmount = 3;
    gheedMenu->wEntryId2 = gheedMenu->wEntryId3; // Gamble label, Trade callback.
    gheedMenu->wEntryId3 = 0;
    gheedMenu->dwEntryFunc3 = 0;
    unitNameInstalled = true;
    return true;
}
Chat originalChat = nullptr;
Chat originalClick = nullptr;
// Only the pinned offline server's inventory (0x20), belt (0x26), and object (0x13) callbacks are replaced.
Chat originalUseItem = nullptr;
Chat originalUseBeltItem = nullptr;
std::atomic<bool> hookPairReady{false};
#include "RoguelikeUberTickets.inc"
struct ArmedReroll {
    void* game = nullptr;
    DWORD playerId = 0;
    DWORD itemId = 0;
    int source = 0;
    std::string epoch;
    RoguelikeLoot::RerollEffect effect = RoguelikeLoot::RerollEffect::None;
    RoguelikeUber::Reservation uber{};
};
ArmedReroll armedReroll; // Server-thread only. No client-supplied destination or object ID.
unsigned runItemUsePackets = 0;
int runItemUseStatus = 0; // 1 seen, 2 item, 3 table, 4 profile, 5 owner, 6 area, 7 run, 8 location, 9 clear, 10 reroll armed, 11 aura used, 12 aura rejected.
} // namespace
namespace ServerSpawns {
bool RerollOfferedChoice(void* game, UnitAny* player,
    const std::shared_ptr<Pending>& choice, DWORD objectId, const ArmedReroll& armed);
struct ArenaLayouts {
    std::array<int, 255> ids{};
    std::array<bool, 255> summit{}, fortress{}, eventPreset{};
    std::array<const RoguelikeSummitGeometry::EncounterPreset*, 255> tinyEncounter{}, smallEncounter{};
    std::array<std::uint64_t, 255> tiles{};
};
bool ReadArenaLayouts(const sgptDataTable& table, ArenaLayouts& layouts);
bool EventMapBound(int level, Pending::ZoneKind kind, bool legacySummit, const Level* live = nullptr,
    const RoguelikeSummitGeometry::EncounterPreset** smallPreset = nullptr);
bool TestEventDestinationAvailable(UnitAny* player, const Pending::Zone& zone);
bool ParseTestMerchantRoles(const json& args, Pending::ZoneKind kind,
    Pending::Zone& zone, std::string& error);
}
namespace {
Create createItem = nullptr;
RollAffix rollAffix = nullptr;

json Failure(const std::string& reason) { return {{"ok", false}, {"error", reason}}; }
bool Integer(const json& value, int64_t minimum, int64_t maximum, int64_t& output) {
    if (!value.is_number_integer()) return false;
    if (value.is_number_unsigned()) {
        uint64_t n = value.get<uint64_t>();
        if (n > static_cast<uint64_t>(maximum)) return false;
        output = static_cast<int64_t>(n);
    } else output = value.get<int64_t>();
    return output >= minimum && output <= maximum;
}
bool Readable(const void* pointer, size_t size) {
    MEMORY_BASIC_INFORMATION memory = {};
    if (!pointer || !VirtualQuery(pointer, &memory, sizeof(memory)) || memory.State != MEM_COMMIT ||
        (memory.Protect & (PAGE_GUARD | PAGE_NOACCESS))) return false;
    uintptr_t begin = reinterpret_cast<uintptr_t>(pointer), end = reinterpret_cast<uintptr_t>(memory.BaseAddress) + memory.RegionSize;
    return begin <= end && size <= end - begin;
}
bool SetSelectorReady() {
    HMODULE server = GetModuleHandleA("D2Game.dll");
    if (!server) return false;
    static const BYTE selector[] = {0x8b,0x8c,0x24,0x24,0x08,0x00,0x00,0x8b,
        0x49,0x40,0x85,0xc9,0x76,0x09,0x49,0x3b,0xca,0x75,0x04,0x89,0x54,0x24,0x10};
    static const BYTE identity[] = {0x8b,0x44,0xc4,0x1c,0x8b,0xb4,0x24,0x20,
        0x08,0x00,0x00,0x50,0x56,0xe8,0x01,0x74,0xff,0xff};
    const BYTE* base = reinterpret_cast<const BYTE*>(server);
    return Readable(base + 0x13cc7, sizeof(selector)) &&
        Readable(base + 0x13d97, sizeof(identity)) &&
        !std::memcmp(base + 0x13cc7, selector, sizeof(selector)) &&
        !std::memcmp(base + 0x13d97, identity, sizeof(identity));
}
bool ExecutableOwned(const void* pointer, HMODULE server) {
    MEMORY_BASIC_INFORMATION memory = {};
    if (!VirtualQuery(pointer, &memory, sizeof(memory)) || memory.State != MEM_COMMIT ||
        !(memory.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY))) return false;
    return memory.AllocationBase == server || memory.AllocationBase == GetModuleHandleA("ProjectDiablo.dll");
}
std::string Code(const ItemsTxt& item) { return GetItemCode(item.szCode); }
sgptDataTable* Tables() {
    if (!Readable(p_D2COMMON_sgptDataTable, sizeof(sgptDataTable*))) return nullptr;
    sgptDataTable* tables = *p_D2COMMON_sgptDataTable;
    return Readable(tables, sizeof(*tables)) ? tables : nullptr;
}
bool ExactAffixes(UnitAny* item, const Pending& request) {
    // The native rare constructor supplies valid quality/name/base state but
    // fills unrequested slots. Rebuild only its modifier list using native
    // removal and affix application, retaining the native base and automod.
    StatList* modifiers = D2COMMON_GetItemPropertyList(item, 0, 0x40);
    if (modifiers) {
        if (!Readable(modifiers, 0x2C) || modifiers->wStatCount1 > 256) return false;
        while (modifiers->wStatCount1) {
            if (!Readable(modifiers->pStat, sizeof(Stat))) return false;
            const WORD before = modifiers->wStatCount1;
            const WORD stat = modifiers->pStat[0].wStatIndex;
            const WORD layer = modifiers->pStat[0].wSubIndex;
            // Measured ordinal10188 backend3A280 removes the stored node at0.
            D2COMMON_SetPropertyStat(modifiers, stat, 0, layer);
            if (modifiers->wStatCount1 >= before) return false;
        }
    }
    D2MagicAffixDataTbl* tables = D2COMMON_10492_DATATBLS_GetMagicAffixDataTables();
    if (!tables || !tables->pMagicAffixTxt || !tables->pMagicPrefix ||
        !tables->pMagicSuffix || !tables->pAutoMagic) return false;
    for (unsigned i = 0; i < 3; ++i)
        item->pItemData->wPrefix[i] = item->pItemData->wSuffix[i] = 0;
    const unsigned automatic = item->pItemData->wAutoPrefix;
    if (automatic) {
        if (automatic > static_cast<unsigned>(tables->nMagicAffixTxtRecordCount)) return false;
        const AutoMagicTxt& record = tables->pMagicAffixTxt[automatic - 1];
        const int offset = static_cast<int>(tables->pAutoMagic - tables->pMagicAffixTxt);
        if (rollAffix(item, 1, 1, 1, 1, automatic - offset, record.dwGroup) != automatic) return false;
    }
    for (bool prefix : {true, false}) {
        const auto& wanted = prefix ? request.prefixes : request.suffixes;
        const int offset = static_cast<int>((prefix ? tables->pMagicPrefix : tables->pMagicSuffix) - tables->pMagicAffixTxt);
        for (unsigned i = 0; i < 3 && wanted[i]; ++i) {
            const WORD actual = rollAffix(item, 1, 1, 1, prefix ? 1 : 0, wanted[i] - offset, 0);
            if (actual != wanted[i]) return false;
            (prefix ? item->pItemData->wPrefix : item->pItemData->wSuffix)[i] = actual;
        }
    }
    return true;
}
struct GroundItemResult {
    UnitAny* item = nullptr;
    const char* error = nullptr;
    int x = 0, y = 0;
    bool staleEpoch = false;
};
GroundItemResult CreateGroundItem(void* game, UnitAny* player, const Pending& request,
    UnitAny* dropper, bool forceSockets, DWORD socketSeed, bool identify,
    int quantityOverride = 0) {
    if (!request.expectedEpoch.empty() &&
        !ObservationTelemetry::MatchesContext(request.expectedEpoch, game, player))
        return {nullptr, "session epoch changed", 0, 0, true};
    if (!game || !player || player->dwType != UNIT_PLAYER || player->dwUnitId != request.playerId ||
        !player->pPath || !player->pPath->pRoom1) return {nullptr, "server player context changed"};
    UnitAny* location = dropper ? dropper : player;
    if (dropper && (!Readable(dropper, sizeof(UnitAny)) ||
        dropper->dwType != UNIT_MONSTER || !dropper->pPath ||
        !Readable(dropper->pPath, sizeof(Path)) || !dropper->pPath->pRoom1))
        return {nullptr, "server monster drop anchor changed"};
    Room1* room = D2COMMON_GetRoomFromUnit(location);
    if (!room || !room->Coll) return {nullptr, "server collision room unavailable"};
    CollMap* collision = room->Coll;
    uint64_t cells = uint64_t(collision->dwSizeGameX) * collision->dwSizeGameY;
    if (!cells || cells > 65536 || !Readable(collision->pMapStart, static_cast<size_t>(cells) * sizeof(WORD)))
        return {nullptr, "server collision map invalid"};
    int x = location->pPath->xPos, y = location->pPath->yPos;
    bool placement = false;
    for (int radius = 0; radius <= 4 && !placement; ++radius) {
        for (int dy = -radius; dy <= radius && !placement; ++dy) {
            for (int dx = -radius; dx <= radius && !placement; ++dx) {
                int px = x + dx, py = y + dy;
                if (px < static_cast<int>(collision->dwPosGameX) || py < static_cast<int>(collision->dwPosGameY)) continue;
                unsigned cx = px - collision->dwPosGameX, cy = py - collision->dwPosGameY;
                if (cx >= collision->dwSizeGameX || cy >= collision->dwSizeGameY ||
                    (collision->pMapStart[cy * collision->dwSizeGameX + cx] & 0x3E01)) continue;
                x = px; y = py; placement = true;
            }
        }
    }
    if (!placement) return {nullptr, "no free nearby ground tile in the loaded server room"};
    Drop drop = {};
    drop.unit = location; drop.game = game; drop.level = request.level;
    drop.baseId = request.baseId; drop.spawnType = ITEM_MODE_ON_GROUND;
    drop.x = x; drop.y = y; drop.room = room;
    // Match native create-then-drop ordering: complete socket stats before room registration.
    drop.initFlags = 1;
    // Every measured constructor wrapper reads this WORD from Game + 0x78.
    drop.format = *reinterpret_cast<WORD*>(static_cast<BYTE*>(game) + 0x78);
    if (request.setId >= 0 && drop.format < 1) return {nullptr, "set item constructor requires expansion item format"};
    drop.quality = request.quality; drop.uniqueIndex = (request.quality == 5 ? request.setId : request.uniqueId) + 1;
    drop.quantityOverride = quantityOverride;
    if (forceSockets) {
        // Use the pinned native forced-drop path so socket seeds and flags are applied before publication.
        drop.force = TRUE;
        drop.flags = ITEM_HASSOCKETS | ITEM_IDENTIFIED; // Forced white items use the native ground flags.
        // The forced constructor takes durability from these fields; zero makes it indestructible.
        const ItemsTxt* baseText = D2COMMON_GetItemText(request.baseId);
        if (!Readable(baseText, sizeof(*baseText)))
            return {nullptr, "forced socket base item data unavailable"};
        const unsigned maximumDurability =
            baseText->bnodurability ? 0u : baseText->bdurability;
        drop.maxDurability = static_cast<int>(maximumDurability);
        drop.minDurability = static_cast<int>(
            RoguelikeLoot::StartingDurability(maximumDurability,
                socketSeed));
    }
    // Keep both constructor seed fields aligned for maximum-socket drops.
    drop.seed = forceSockets ? socketSeed : request.seed;
    drop.itemSeed = forceSockets ? socketSeed : request.seed;
    drop.generationFlags = RoguelikeLoot::DropGenerationFlags(forceSockets);
    if (request.quality == 4 || request.quality == 6) {
        D2MagicAffixDataTbl* affixes = D2COMMON_10492_DATATBLS_GetMagicAffixDataTables();
        if (!affixes || !affixes->pMagicAffixTxt || !affixes->pMagicPrefix || !affixes->pMagicSuffix)
            return {nullptr, "server affix tables unavailable"};
        // Public IDs and stored item affixes are global one-based records.
        // The constructor's preferred indices are relative to each kind table.
        const int prefixOffset = static_cast<int>(affixes->pMagicPrefix - affixes->pMagicAffixTxt);
        const int suffixOffset = static_cast<int>(affixes->pMagicSuffix - affixes->pMagicAffixTxt);
        for (unsigned i = 0; i < 3; ++i) {
            drop.prefixes[i] = request.prefixes[i] ? request.prefixes[i] - prefixOffset : 0;
            drop.suffixes[i] = request.suffixes[i] ? request.suffixes[i] - suffixOffset : 0;
        }
    }
    Create constructor = originalNaturalDrop ? originalNaturalDrop : createItem;
    if (!constructor) return {nullptr, "native server item constructor unavailable"};
    UnitAny* item = constructor(game, &drop, 1);
    if (!item || !item->pItemData) return {item, "native server constructor returned no item"};
    D2COMMON_SetItemFlag(item, 0x2000, FALSE); // not a vendor-store item
    if (identify) D2COMMON_SetItemFlag(item, 0x10, TRUE);
    return {item, nullptr, x, y};
}
json Generate(void* game, UnitAny* player, const Pending& request,
    UnitAny* dropper = nullptr, bool forceSockets = false,
    DWORD socketSeed = 0) {
    const GroundItemResult generated = CreateGroundItem(
        game, player, request, dropper, forceSockets, socketSeed, true);
    if (generated.staleEpoch)
        return {{"ok", false}, {"code", "stale_epoch"}, {"error", generated.error},
            {"request_id", request.id}};
    if (generated.error) return Failure(generated.error);
    UnitAny* item = generated.item;
    const int x = generated.x, y = generated.y;
    json result = {{"ok", true}, {"status", "spawned"}, {"request_id", request.id},
        {"item_id", item->dwUnitId}, {"class_id", item->dwTxtFileNo}, {"quality", item->pItemData->dwQuality},
        {"file_index", item->pItemData->dwFileIndex}, {"server_thread_id", GetCurrentThreadId()},
        {"position", {{"x", x}, {"y", y}}}, {"prefixes", item->pItemData->wPrefix}, {"suffixes", item->pItemData->wSuffix}};
    const ItemsTxt* base = D2COMMON_GetItemText(item->dwTxtFileNo);
    result["code"] = base ? json(Code(*base)) : json(nullptr);
    if (item->dwMode != ITEM_MODE_ON_GROUND || item->pItemData->dwQuality != static_cast<DWORD>(request.quality) ||
        ((request.uniqueId >= 0 && item->pItemData->dwFileIndex != static_cast<DWORD>(request.uniqueId)) ||
         (request.setId >= 0 && item->pItemData->dwFileIndex != static_cast<DWORD>(request.setId)))) {
        result["ok"] = false; result["error"] = "created item identity or ground mode does not match; inspect item_id, do not retry";
        return result;
    }
    if (request.setId >= 0) {
        result["set_item_id"] = request.setId;
        sgptDataTable* tables = Tables();
        if (!tables || request.setId >= static_cast<int>(tables->dwSetItemsRecs) ||
            !Readable(tables->pSetItemsTxt, size_t(tables->dwSetItemsRecs) * sizeof(SetItemsTxt))) {
            result["ok"] = false; result["error"] = "created set item table no longer readable; inspect item_id";
            return result;
        }
        const SetItemsTxt& selected = tables->pSetItemsTxt[request.setId];
        result["set_item_name"] = std::string(selected.szName, strnlen(selected.szName, sizeof(selected.szName)));
        if (!Readable(base, sizeof(*base)) || Code(*base) != GetItemCode(selected.szCode)) {
            result["ok"] = false; result["error"] = "created set item base does not match selected table row; inspect item_id, do not retry";
            return result;
        }
    }
    if (request.exactAffixes) {
        if (!ExactAffixes(item, request)) {
            result["ok"] = false;
            result["error"] = "native exact-affix application failed; inspect item_id, do not retry";
            return result;
        }
        result["prefixes"] = item->pItemData->wPrefix;
        result["suffixes"] = item->pItemData->wSuffix;
    }
    for (unsigned i = 0; i < 3; ++i) {
        if ((request.exactAffixes && item->pItemData->wPrefix[i] != request.prefixes[i]) ||
            (request.exactAffixes && item->pItemData->wSuffix[i] != request.suffixes[i])) {
            result["ok"] = false; result["error"] = "constructor did not materialize the requested affix set; inspect item_id, do not retry";
            return result;
        }
    }
    if (!request.properties.empty()) {
        StatList* list = D2COMMON_GetItemPropertyList(item, 0, 0x40);
        if (!list) {
            list = D2COMMON_AllocatePropertyList(reinterpret_cast<void*>(item->_1), 0x40, 0, UNIT_ITEM, item->dwUnitId);
            if (list) D2COMMON_AttachPropertyList(item, list, TRUE);
        }
        if (!list) { result["ok"] = false; result["error"] = "created item modifier allocation failed; inspect item_id"; return result; }
        for (const auto& property : request.properties)
            D2COMMON_SetPropertyStat(list, property.id, property.value, property.layer);
    }
    result["properties"] = json::array();
    for (const auto& property : request.properties)
        result["properties"].push_back({{"stat_id", property.id}, {"layer", property.layer},
            {"value", D2COMMON_GetUnitStat(item, property.id, property.layer)}});
    return result;
}
std::string_view ChatMessageText(BYTE* packet, int size) {
    if (!packet || size < 4 || size > 128 || packet[0] != 0x15 ||
        packet[1] != 1 || packet[2] != 0) return {};
    const char* text = reinterpret_cast<const char*>(packet + 3);
    const char* end = static_cast<const char*>(memchr(text, 0, size - 3));
    return end ? std::string_view(text, static_cast<size_t>(end - text)) : std::string_view{};
}
bool SelectSpecificItemSpawn(Pending& request, std::string_view selector, uint32_t id, std::string& code) {
    sgptDataTable* tables = Tables();
    if (!tables) return false;
    if (selector == "unique") {
        if (!tables->dwUniqItemsRecs || tables->dwUniqItemsRecs > 32768 || id >= tables->dwUniqItemsRecs ||
            !Readable(tables->pUniqueItemsTxt, tables->dwUniqItemsRecs * sizeof(UniqueItemsTxt))) return false;
        const UniqueItemsTxt& item = tables->pUniqueItemsTxt[id];
        if (!(item.dwUniqueItemFlags & 1) || item.wLvl > request.level) return false;
        request.quality = 7;
        request.uniqueId = static_cast<int>(id);
        code = GetItemCode(item.szCode);
        return true;
    }
    if (selector != "set" || !tables->dwSetItemsRecs || tables->dwSetItemsRecs > 32768 ||
        !tables->dwSetsRecs || tables->dwSetsRecs > 32768 || id >= tables->dwSetItemsRecs ||
        !Readable(tables->pSetItemsTxt, size_t(tables->dwSetItemsRecs) * sizeof(SetItemsTxt)) ||
        !Readable(tables->pSetsTxt, size_t(tables->dwSetsRecs) * sizeof(SetsTxt))) return false;
    const SetItemsTxt& item = tables->pSetItemsTxt[id];
    if (item.nSetId >= tables->dwSetsRecs || item.wLvl > request.level) return false;
    request.quality = 5;
    request.setId = static_cast<int>(id);
    code = GetItemCode(item.szCode);
    return true;
}
bool SelectBaseItemSpawn(Pending& request, std::string_view selector, std::string_view argument,
    std::string& code) {
    if (selector.size() < 3 || selector.size() > 4) return false;
    for (unsigned char c : selector) {
        if (c >= 'A' && c <= 'Z') c = static_cast<unsigned char>(c - 'A' + 'a');
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'))) return false;
        code.push_back(static_cast<char>(c));
    }
    if (argument.empty()) return true;
    if (argument == "magic") request.quality = 4;
    else if (argument == "rare") request.quality = 6;
    else return false;
    return true;
}
int SpawnableItemBaseId(const std::string& code) {
    D2ItemDataTbl* bases = D2COMMON_10535_DATATBLS_GetItemDataTables();
    if (!bases || bases->nItemsTxtRecordCount <= 0 || bases->nItemsTxtRecordCount > 32768 ||
        !Readable(bases->pItemsTxt, bases->nItemsTxtRecordCount * sizeof(ItemsTxt))) return -1;
    int baseId = -1;
    for (int i = 0; i < bases->nItemsTxtRecordCount; ++i) {
        if (Code(bases->pItemsTxt[i]) != code) continue;
        if (baseId >= 0) return -1;
        baseId = i;
    }
    return baseId >= 0 && bases->pItemsTxt[baseId].bspawnable ? baseId : -1;
}
bool SpawnItemFromChat(void* game, UnitAny* player, std::string_view command) {
    if (!player || player->dwType != UNIT_PLAYER || command.empty()) return false;
    const size_t separator = command.find(' ');
    const std::string_view selector = command.substr(0, separator);
    const std::string_view argument = separator == std::string_view::npos ?
        std::string_view{} : command.substr(separator + 1);
    if (selector.empty() || (separator != std::string_view::npos &&
        (argument.empty() || argument.find(' ') != std::string_view::npos))) return false;
    Pending request;
    request.id.assign(32, '0');
    request.playerId = player->dwUnitId;
    std::string code;
    if (selector == "unique" || selector == "set") {
        uint32_t id = 0;
        if (argument.empty()) return false;
        const auto parsed = std::from_chars(argument.data(), argument.data() + argument.size(), id);
        if (parsed.ec != std::errc{} || parsed.ptr != argument.data() + argument.size()) return false;
        if (!SelectSpecificItemSpawn(request, selector, id, code)) return false;
    } else if (!SelectBaseItemSpawn(request, selector, argument, code)) return false;
    request.baseId = SpawnableItemBaseId(code);
    if (request.baseId < 0) return false;
    return Generate(game, player, request).value("ok", false);
}
bool SpawnMonsterFromChat(void* game, UnitAny* player, std::string_view text) {
    uint32_t classId = 0;
    const auto parsed = std::from_chars(text.data(), text.data() + text.size(), classId);
    if (text.empty() || parsed.ec != std::errc{} || parsed.ptr != text.data() + text.size()) return false;
    json spec = {{"class_id", classId}};
    json args = {{"request_id", std::string(32, '0')}, {"enemies", json::array({spec})}};
    ServerMonsters::Request request;
    std::string error;
    if (!ServerMonsters::Parse(args, ServerMonsters::Operation::Spawn, request, error)) return false;
    return ServerMonsters::Execute(game, player, request).value("ok", false);
}
bool SetPlayerFromChat(void* game, UnitAny* player, std::string_view command) {
    const size_t separator = command.find(' ');
    if (separator == std::string_view::npos || separator == 0 || separator + 1 == command.size() ||
        command.find(' ', separator + 1) != std::string_view::npos) return false;
    const std::string_view name = command.substr(0, separator);
    const std::string_view number = command.substr(separator + 1);
    CharacterState::ProgressionField field;
    if (name == "level") field = CharacterState::ProgressionField::Level;
    else if (name == "stats") field = CharacterState::ProgressionField::StatPoints;
    else if (name == "skills") field = CharacterState::ProgressionField::SkillPoints;
    else return false;
    uint32_t value = 0;
    const auto parsed = std::from_chars(number.data(), number.data() + number.size(), value);
    return parsed.ec == std::errc{} && parsed.ptr == number.data() + number.size() &&
        CharacterState::SetProgression(game, player, field, value);
}
bool HandleGameChatCommand(void* game, UnitAny* player, BYTE* packet, int size) {
    const std::string_view text = ChatMessageText(packet, size);
    constexpr std::string_view itemPrefix = "/spawn-item ";
    constexpr std::string_view monsterPrefix = "/spawn-monster ";
    constexpr std::string_view playerPrefix = "/player ";
    if (text.size() > itemPrefix.size() &&
        text.substr(0, itemPrefix.size()) == itemPrefix)
        return SpawnItemFromChat(game, player, text.substr(itemPrefix.size()));
    if (text.size() > monsterPrefix.size() &&
        text.substr(0, monsterPrefix.size()) == monsterPrefix)
        return SpawnMonsterFromChat(game, player, text.substr(monsterPrefix.size()));
    if (text.size() > playerPrefix.size() &&
        text.substr(0, playerPrefix.size()) == playerPrefix)
        return SetPlayerFromChat(game, player, text.substr(playerPrefix.size()));
    return false;
}
UnitAny* FindRolledItem(void* game, DWORD id);
// Use zone item levels for drops; starter gear remains character-level eligible.
bool RewardLevelsValid(int itemLevel, int playerLevel) {
    return itemLevel >= 1 && itemLevel <= 99 &&
        playerLevel >= 1 && playerLevel <= 99;
}
bool RewardBaseRowEligible(const ItemsTxt& row, int itemLevel,
    int playerLevel, bool starter, RoguelikeLoot::BaseKind kind,
    bool allowStackable = false) {
    if (!row.bspawnable || row.bquest || (row.bstackable && !allowStackable) ||
        (kind == RoguelikeLoot::BaseKind::Equipment && row.buseable))
        return false;
    if (!row.binvwidth || !row.binvheight) return false;
    if (!RoguelikeLoot::RewardBaseLevelsEligible(
            row.blevel, row.blevelreq, itemLevel, playerLevel, starter,
            kind == RoguelikeLoot::BaseKind::Charm))
        return false;
    return !starter || row.dwnormcode == row.dwcode;
}
const ItemsTxt* RewardBaseRow(const D2ItemDataTbl* table, int index,
    int itemLevel, int playerLevel, bool starter,
    RoguelikeLoot::BaseKind kind) {
    if (!table || !table->pItemsTxt || index < 0 ||
        index >= table->nItemsTxtRecordCount)
        return nullptr;
    if (!RewardLevelsValid(itemLevel, playerLevel)) return nullptr;
    const ItemsTxt* row = table->pItemsTxt + index;
    if (!Readable(row, sizeof(*row)) ||
        !RewardBaseRowEligible(*row, itemLevel, playerLevel, starter, kind))
        return nullptr;
    return row;
}
bool RewardBaseItemTypeValid(const sgptDataTable* itemTypes,
    const ItemsTxt& row) {
    if (!itemTypes || !itemTypes->pItemsTypeTxt ||
        !itemTypes->dwItemsTypeRecs || itemTypes->dwItemsTypeRecs > 32768 ||
        row.nType >= itemTypes->dwItemsTypeRecs)
        return false;
    return Readable(&itemTypes->pItemsTypeTxt[row.nType],
        sizeof(D2ItemTypesTxt));
}
// Bulk reward selection has already authenticated both compiled table ranges.
bool RewardBaseEligible(const D2ItemDataTbl& table, const ItemsTxt& base,
    int index, bool starter, int sockets, RoguelikeLoot::BaseKind kind,
    int charmSize) {
    const int equipmentCount =
        table.nWeaponsTxtRecordCount + table.nArmorTxtRecordCount;
    if (kind == RoguelikeLoot::BaseKind::Equipment)
        return index < equipmentCount &&
            (!sockets || base.bgemsockets >= sockets) &&
            (!starter || (base.wreqstr <= 25 && base.wreqdex <= 25));
    if (index < equipmentCount) return false;
    return RoguelikeLoot::RewardSpecialBaseCode(base.szCode, kind, charmSize);
}
bool RewardBase(const D2ItemDataTbl* table, const sgptDataTable* itemTypes,
    int index, int itemLevel, int playerLevel, bool starter, int sockets,
    RoguelikeLoot::BaseKind kind, int charmSize) {
    const ItemsTxt* base = RewardBaseRow(
        table, index, itemLevel, playerLevel, starter, kind);
    return base && RewardBaseItemTypeValid(itemTypes, *base) &&
        RewardBaseEligible(*table, *base, index, starter, sockets, kind, charmSize);
}
bool RewardItemTypesValid(const sgptDataTable* records) {
    if (!records || !Readable(records, sizeof(*records))) return false;
    if (!records->pItemsTypeTxt || !records->dwItemsTypeRecs ||
        records->dwItemsTypeRecs > 32768)
        return false;
    return Readable(records->pItemsTypeTxt,
        size_t(records->dwItemsTypeRecs) * sizeof(D2ItemTypesTxt));
}
bool RewardBaseTableValid(const D2ItemDataTbl* bases) {
    if (!bases || bases->nWeaponsTxtRecordCount < 1 ||
        bases->nArmorTxtRecordCount < 1 ||
        bases->nItemsTxtRecordCount > 32768)
        return false;
    const int equipmentCount =
        bases->nWeaponsTxtRecordCount + bases->nArmorTxtRecordCount;
    return bases->nItemsTxtRecordCount >= equipmentCount &&
        Readable(bases->pItemsTxt,
            size_t(bases->nItemsTxtRecordCount) * sizeof(ItemsTxt)) &&
        bases->pWeapons == bases->pItemsTxt &&
        bases->pArmor == bases->pItemsTxt + bases->nWeaponsTxtRecordCount &&
        bases->pMisc == bases->pItemsTxt + equipmentCount;
}
bool RewardTables(D2ItemDataTbl*& bases, sgptDataTable*& records) {
    bases = D2COMMON_10535_DATATBLS_GetItemDataTables();
    records = Tables();
    return RewardBaseTableValid(bases) && RewardItemTypesValid(records);
}
unsigned MaximumNativeSockets(const D2ItemDataTbl* bases,
    const sgptDataTable* itemTypes, int baseId, int itemLevel) {
    if (!bases || !bases->pItemsTxt || !itemTypes ||
        !itemTypes->pItemsTypeTxt || baseId < 0 ||
        baseId >= bases->nItemsTxtRecordCount ||
        !itemTypes->dwItemsTypeRecs || itemLevel < 1 || itemLevel > 99)
        return 0;
    const ItemsTxt& base = bases->pItemsTxt[baseId];
    if (base.nType >= itemTypes->dwItemsTypeRecs) return 0;
    const D2ItemTypesTxt& type = itemTypes->pItemsTypeTxt[base.nType];
    const unsigned typeMaximum = RoguelikeLoot::SocketTypeMaximum(
        itemLevel, type.nMaxSock1, type.nMaxSock25, type.nMaxSock40);
    return RoguelikeLoot::MaximumSockets(base.bgemsockets, typeMaximum,
        RoguelikeLoot::RewardSocketCap(itemLevel), base.binvwidth * base.binvheight);
}
bool RewardQualityAllowed(const D2ItemDataTbl* bases,
    const sgptDataTable* itemTypes, int baseId, int quality) {
    if (!bases || !bases->pItemsTxt || !itemTypes ||
        !itemTypes->pItemsTypeTxt || baseId < 0 ||
        baseId >= bases->nItemsTxtRecordCount) return false;
    const ItemsTxt& base = bases->pItemsTxt[baseId];
    if (base.nType >= itemTypes->dwItemsTypeRecs) return false;
    const D2ItemTypesTxt& type = itemTypes->pItemsTypeTxt[base.nType];
    return RoguelikeLoot::TypeAllowsQuality(
        quality, type.nNormal != 0, type.nMagic != 0, type.nRare != 0);
}
bool MarketTypeFactsForBase(const D2ItemDataTbl* bases,
    const sgptDataTable* records, int baseId, int itemLevel,
    MerchantQuality::ItemTypeFacts& facts) {
    if (!bases || !bases->pItemsTxt || !records ||
        !records->pItemsTypeTxt || !records->dwItemsTypeRecs ||
        records->dwItemsTypeRecs > 32768 ||
        baseId < 0 || baseId >= bases->nItemsTxtRecordCount ||
        itemLevel < 1 || itemLevel > 99)
        return false;
    const ItemsTxt& base = bases->pItemsTxt[baseId];
    if (base.nType >= records->dwItemsTypeRecs) return false;
    std::array<WORD, 64> queue{};
    std::array<std::uint32_t, 64> ancestry{};
    size_t count = 1;
    queue[0] = base.nType;
    for (size_t at = 0; at < count; ++at) {
        const WORD index = queue[at];
        if (index >= records->dwItemsTypeRecs) return false;
        const D2ItemTypesTxt& type = records->pItemsTypeTxt[index];
        memcpy(&ancestry[at], type.szCode, sizeof(ancestry[at]));
        const WORD parents[] = {type.nEquiv1, type.nEquiv2};
        for (WORD parent : parents) {
            if (!parent) continue;
            if (parent >= records->dwItemsTypeRecs) return false;
            bool seen = false;
            for (size_t i = 0; i < count; ++i)
                if (queue[i] == parent) { seen = true; break; }
            if (seen) continue;
            if (count == queue.size()) return false;
            queue[count++] = parent;
        }
    }
    const int equipmentCount =
        bases->nWeaponsTxtRecordCount + bases->nArmorTxtRecordCount;
    DWORD directCode = 0;
    memcpy(&directCode, records->pItemsTypeTxt[base.nType].szCode,
        sizeof(directCode));
    facts = {
        MerchantQuality::TypeTraitsFromAncestry(ancestry.data(), count),
        directCode,
        MerchantQuality::ClassForType(directCode),
        baseId < equipmentCount &&
            MaximumNativeSockets(bases, records, baseId, itemLevel) > 0
    };
    return true;
}
thread_local const MerchantQuality::StarterBase* constructingStarter = nullptr;
int MarketTabForStockItem(UnitAny* item,
    MerchantQuality::Merchant role) {
    if (!stockMarketBases || !stockMarketTypes || !stockMarketPlayer ||
        !Readable(item, sizeof(UnitAny)) || item->dwType != UNIT_ITEM)
        return -1;
    const int baseId = static_cast<int>(item->dwTxtFileNo);
    const int playerClass = static_cast<int>(stockMarketPlayer->dwTxtFileNo);
    const int itemLevel = MerchantQuality::StockItemLevel(MarketStockDepth());
    if (!itemLevel) return -1;
    MerchantQuality::ItemTypeFacts facts{};
    if (!MarketTypeFactsForBase(
            stockMarketBases, stockMarketTypes, baseId, itemLevel, facts))
        return -1;
    if (!Readable(item->pItemData, sizeof(ItemData))) return -1;
    const int quality = item->pItemData->dwQuality;
    const ItemsTxt& base = stockMarketBases->pItemsTxt[baseId];
    if (quality == 2) {
        const auto* starter = constructingStarter ? constructingStarter : StarterQuote(item->dwUnitId);
        if (starter) return role == starter->merchant && base.dwcode == starter->code ? starter->tab : -1;
    }
    const auto category = MerchantQuality::ClassifyItem(
        role, facts, quality, base.dwcode);
    if (!MerchantQuality::MayStockItem(role, category, facts.itemClass,
            playerClass, quality, base.dwcode) ||
        !RewardQualityAllowed(stockMarketBases, stockMarketTypes,
            baseId, quality))
        return -1;
    return MerchantQuality::StoreTab(role, category);
}
struct MarketRoleCandidate {
    DWORD code = 0;
    MerchantQuality::Category category = MerchantQuality::Category::Unknown;
    int quality = 2;
    bool superiorAllowed = false;
    bool rareAllowed = false;
};
bool MarketRoleCandidateForBase(const D2ItemDataTbl* bases,
    const sgptDataTable* records, int baseId, int itemLevel, int depth,
    int playerClass, MerchantQuality::Merchant role,
    MarketRoleCandidate& candidate) {
    if (!RewardLevelsValid(itemLevel, depth) || baseId < 0 ||
        baseId >= bases->nItemsTxtRecordCount)
        return false;
    const ItemsTxt& base = bases->pItemsTxt[baseId];
    const int equipmentCount =
        bases->nWeaponsTxtRecordCount + bases->nArmorTxtRecordCount;
    if (!base.bspawnable || base.bquest || base.bunique || !base.binvwidth ||
        !base.binvheight || (baseId < equipmentCount && base.buseable) ||
        !RoguelikeLoot::RewardBaseLevelsEligible(base.blevel,
            base.blevelreq, itemLevel, depth, false, false) ||
        !RewardBaseItemTypeValid(records, base))
        return false;
    if (MerchantQuality::ForbiddenCode(base.dwcode)) return false;
    MerchantQuality::ItemTypeFacts facts{};
    if (!MarketTypeFactsForBase(bases, records, baseId, itemLevel, facts))
        return false;
    const auto category = MerchantQuality::ClassifyItem(
        role, facts, 2, base.dwcode);
    // Throwing knives use native stack quantities; other stackable
    // equipment is excluded from the custom stock pool.
    if (baseId < equipmentCount && base.bstackable &&
        category != MerchantQuality::Category::ThrowingKnife)
        return false;
    const int quality = MerchantQuality::IsEquipment(category) ? 4 : 2;
    if (!MerchantQuality::MayStockItem(role, category, facts.itemClass,
            playerClass, quality, base.dwcode) ||
        !RewardQualityAllowed(bases, records, baseId, quality))
        return false;
    const bool superiorAllowed = MerchantQuality::IsSocketableBase(category) &&
        RewardQualityAllowed(bases, records, baseId, 3);
    const bool rareAllowed = MerchantQuality::IsEquipment(category) &&
        RewardQualityAllowed(bases, records, baseId, 6);
    candidate = {base.dwcode, category, quality, superiorAllowed, rareAllowed};
    return true;
}
// Before the trade is marked ready, pack the native rolls from opposite
// edges. Unequal counts can share one boundary column. Keep each item's
// server coordinates in sync with its cell for purchases and removal.
bool ArrangeMarketJewelry(UnitAny** cells, int itemLevel) {
    std::array<UnitAny*, 100> ordered{};
    unsigned left = 0, right = 100;
    for (unsigned i = 0; i < 100; ++i) {
        UnitAny* item = cells[i];
        if (!item) continue;
        if (!Readable(item, sizeof(UnitAny)) || item->dwType != UNIT_ITEM ||
            !Readable(item->pItemPath, sizeof(ItemPath)) ||
            item->pItemPath->dwPosX != i % 10 || item->pItemPath->dwPosY != i / 10)
            return MarketEquipmentFailure("invalid_jewelry_position");
        MerchantQuality::ItemTypeFacts facts{};
        if (!MarketTypeFactsForBase(stockMarketBases, stockMarketTypes,
                item->dwTxtFileNo, itemLevel, facts))
            return MarketEquipmentFailure("invalid_jewelry_base");
        if (facts.traits & MerchantQuality::TypeRing)
            ordered[left++] = item;
        else if (facts.traits & MerchantQuality::TypeAmulet)
            ordered[--right] = item;
        else
            return MarketEquipmentFailure("invalid_jewelry_type");
    }
    // Native cells are row-major; the display order here is column-major.
    for (unsigned i = 0; i < 100; ++i) {
        const unsigned x = i / 10, y = i % 10;
        UnitAny* item = ordered[i];
        cells[y * 10 + x] = item;
        if (item) {
            item->pItemPath->dwPosX = x;
            item->pItemPath->dwPosY = y;
        }
    }
    return true;
}
unsigned OwnedEssences(UnitAny* player) {
    Inventory* inventory = player->pInventory;
    if (!Readable(inventory, sizeof(Inventory)) ||
        inventory->dwSignature != 0x01020304 || inventory->pOwner != player) return 0;
    unsigned mask = 0, visited = 0;
    for (UnitAny* item = D2COMMON_GetItemFromInventory(inventory); item;
         item = D2COMMON_GetNextItemFromInventory(item)) {
        if (++visited > 4096 || !Readable(item, sizeof(UnitAny)) || item->dwType != UNIT_ITEM ||
            !Readable(item->pItemData, sizeof(ItemData)) ||
            item->pItemData->pOwnerInventory != inventory) break;
        if (item->dwMode != ITEM_MODE_INV_STASH_CUBE_STORE) continue;
        const ItemsTxt* base = D2COMMON_GetItemText(item->dwTxtFileNo);
        if (Readable(base, sizeof(ItemsTxt))) mask |= RoguelikeEssences::Mask(base->dwcode);
        if (mask == 15) break;
    }
    return mask;
}
// The essence is not spawnable random equipment, nor permanent vendor stock.
// Insert once before equipment consumes the grid. BCAA0 only allows bulk
// buying for permanent stock, so a shift-click also removes this one unit.
bool StockMarketEssence(void* game, UnitAny* npc, int itemLevel, int depth) {
    const int area = runStage.load(std::memory_order_acquire);
    if (!MarketActive(area)) return true;
    auto& offer = zoneSlots[area].essenceOffer;
    if (!offer.npcId || offer.npcId != npc->dwUnitId || offer.stocked) return true;
    const DWORD code = RoguelikeEssences::Code(offer.index);
    int baseId = -1;
    const ItemsTxt* base = D2COMMON_GetItemTextFromItemCode(code, &baseId);
    if (baseId < stockMarketBases->nWeaponsTxtRecordCount + stockMarketBases->nArmorTxtRecordCount ||
        baseId >= stockMarketBases->nItemsTxtRecordCount ||
        base != stockMarketBases->pItemsTxt + baseId || base->dwcode != code ||
        !base->bstackable || base->dwspawnstack != 1)
        return MarketEquipmentFailure("invalid_essence_base");
    UnitAny* item = CreateMarketStockItem(game, npc, code, 2, itemLevel, depth);
    if (!item) return MarketEquipmentFailure("essence_placement_failed");
    offer.stocked = true;
    offer.itemId = item->dwUnitId;
    essenceQuoteId.store(RoguelikeEssences::QuoteId(npc->dwTxtFileNo, offer.itemId),
        std::memory_order_release);
    ++marketEquipmentDiagnostic.totalPlaced;
    return true;
}
bool FillGheedStock(void* game, UnitAny* npc, int playerClass) {
    gheedQuotes.Clear();
    const int area = runStage.load(std::memory_order_acquire);
    const auto& zone = zoneSlots[area];
    const int depth = MarketStockDepth();
    const int itemLevel = MerchantQuality::StockItemLevel(depth);
    if (zone.gheedSold == RoguelikeGheed::kSoldOut) {
        marketEquipmentDiagnostic.status = "sold_out";
        return true;
    }
    if (!GheedUniqueTable(stockMarketTypes)) return MarketEquipmentFailure("invalid_gheed_uniques");
    const int count = stockMarketBases->nWeaponsTxtRecordCount + stockMarketBases->nArmorTxtRecordCount;
    std::bitset<32768> named;
    const auto indexOf = [count](DWORD code) {
        int id = -1;
        const auto* base = D2COMMON_GetItemTextFromItemCode(code, &id);
        return id >= 0 && id < count && base == stockMarketBases->pItemsTxt + id &&
            base->dwcode == code && !base->bquest && !base->bstackable ? id : -1;
    };
    for (unsigned i = 0; i < stockMarketTypes->dwUniqItemsRecs; ++i) {
        const auto& row = stockMarketTypes->pUniqueItemsTxt[i];
        if (!RoguelikeGheed::Eligible(row)) continue;
        const int id = indexOf(row.dwCode);
        if (id >= 0) named.set(id);
    }
    // Reservoir-sample distinct full families. Replay the same five draws
    // on a native inventory reset or checkpoint restore, skipping sold slots.
    auto random = RoguelikeEssences::Random(runCharacterName, area, zone.absoluteDepth,
        RoguelikeGheed::kVendor);
    std::array<DWORD, RoguelikeGheed::kChoices> codes{};
    unsigned eligible = 0;
    for (int id = 0; id < count; ++id) {
        const auto& base = stockMarketBases->pItemsTxt[id];
        if (!named[id] || base.dwcode != base.dwnormcode) continue;
        const int exceptional = indexOf(base.dwubercode), elite = indexOf(base.dwultracode);
        if (exceptional < 0 || elite < 0 || exceptional == id || elite == id || exceptional == elite ||
            !named[exceptional] || !named[elite] ||
            stockMarketBases->pItemsTxt[exceptional].dwnormcode != base.dwcode ||
            stockMarketBases->pItemsTxt[elite].dwnormcode != base.dwcode) continue;
        MarketRoleCandidate candidate{};
        if (!MarketRoleCandidateForBase(stockMarketBases, stockMarketTypes, id,
                itemLevel, depth, playerClass, MerchantQuality::Merchant::Gheed, candidate)) continue;
        const unsigned slot = eligible < codes.size() ? eligible : random() % (eligible + 1);
        if (slot < codes.size()) codes[slot] = base.dwcode;
        ++eligible;
    }
    marketEquipmentDiagnostic.eligible = eligible;
    if (eligible < codes.size()) return MarketEquipmentFailure("insufficient_gheed_families");
    for (unsigned i = 0; i < codes.size(); ++i) {
        if (zone.gheedSold & (1u << i)) continue;
        // BEE88 uses the last parameter only for native base upgrading.
        // Suppress that roll: the actual tier is selected at purchase.
        UnitAny* stock = CreateMarketStockItem(game, npc, codes[i], 4, itemLevel, 1);
        if (!stock) return MarketEquipmentFailure("gheed_placement_failed");
        if (!stock->pItemData || stock->pItemData->pOwnerInventory != npc->pInventory)
            return MarketEquipmentFailure("gheed_owner_mismatch");
        gheedQuotes.ids[i].store(stock->dwUnitId, std::memory_order_release);
        ++marketEquipmentDiagnostic.totalPlaced;
    }
    marketEquipmentDiagnostic.status = "completed";
    return true;
}
bool ReadableStatArray(const StatList* list, size_t limit);
bool PrepareStarterBase(UnitAny* item, const ItemsTxt& base) {
    // Even normal equipment can roll class skills with a required level
    // and a large markup. Remove only S14 item_singleskill layers; keep
    // native base effects (splash, cast speed, quiver damage, etc.).
    StatList* mods = D2COMMON_GetItemPropertyList(item, 0, 0x40);
    if (mods) {
        if (!ReadableStatArray(mods, 256)) return false;
        for (unsigned i = mods->wStatCount1; i > 0; --i) {
            const Stat stat = mods->pStat[i - 1];
            if (stat.wStatIndex != 107) continue;
            D2COMMON_SetPropertyStat(mods, stat.wStatIndex, 0, stat.wSubIndex);
            if (D2COMMON_GetStatValueFromStatList(mods, stat.wStatIndex, stat.wSubIndex))
                return false;
        }
    }
    if (!base.bstackable) return true;
    setNativeItemStat(item, STAT_AMMOQUANTITY, base.dwspawnstack, 0);
    return D2COMMON_GetUnitStat(item, STAT_AMMOQUANTITY, 0) == base.dwspawnstack;
}
bool StockStarterBases(void* game, UnitAny* npc, int itemLevel, MerchantQuality::Merchant role) {
    unsigned placed = 0;
    for (size_t i = 0; i < MerchantQuality::kStarterStock.size(); ++i) {
        const auto& starter = MerchantQuality::kStarterStock[i];
        if (starter.merchant != role) continue;
        int id = -1;
        const ItemsTxt* base = D2COMMON_GetItemTextFromItemCode(starter.code, &id);
        if (id < 0 || id >= stockMarketBases->nItemsTxtRecordCount ||
            base != stockMarketBases->pItemsTxt + id || !base->bspawnable ||
            base->bquest || base->bunique || base->blevelreq > 1 ||
            !RewardQualityAllowed(stockMarketBases, stockMarketTypes, id, 2))
            return MarketEquipmentFailure("invalid_starter_base");
        constructingStarter = &starter;
        // Stock level one disables BEE88's native tier upgrade.
        UnitAny* item = CreateMarketStockItem(game, npc, starter.code, 2, itemLevel, 1);
        constructingStarter = nullptr;
        if (!item || !PrepareStarterBase(item, *base))
            return MarketEquipmentFailure("starter_placement_failed");
        starterQuoteIds[i].store(item->dwUnitId, std::memory_order_release);
        ++placed;
    }
    // Only a complete assortment counts as a ready fill. BF810 clears
    // incomplete inventories before the next open.
    marketEquipmentDiagnostic.totalPlaced += placed;
    return true;
}
bool FillMarketRoleStock(void* game, UnitAny* player, UnitAny* npc) {
    const unsigned attempts = marketEquipmentDiagnostic.attempts + 1;
    marketEquipmentDiagnostic = {};
    marketEquipmentDiagnostic.attempts = attempts;
    marketEquipmentDiagnostic.npcClass = npc ? npc->dwTxtFileNo : 0;
    marketEquipmentDiagnostic.playerId = player ? player->dwUnitId : 0;
    marketEquipmentDiagnostic.status = "checking_context";
    MerchantQuality::Merchant role{};
    if (!MarketMerchantRole(npc ? npc->dwTxtFileNo : 0, role) ||
        !IsCustomMarketRole(role))
        return MarketEquipmentFailure("not_a_custom_trade_role");
    if (!originalStoreItem || !originalMarketRandom)
        return MarketEquipmentFailure("missing_native_stock_functions");
    if (!stockMarketPlayer || stockMarketPlayer != player ||
        stockMarketNpc != npc || !stockMarketBases || !stockMarketTypes)
        return MarketEquipmentFailure("inactive_market_scope");
    if (!RewardBaseTableValid(stockMarketBases) ||
        !RewardItemTypesValid(stockMarketTypes))
        return MarketEquipmentFailure("invalid_reward_tables");
    if (!Readable(npc->pInventory, sizeof(Inventory)))
        return MarketEquipmentFailure("invalid_npc_inventory");
    const int depth = MarketStockDepth();
    const int playerClass = static_cast<int>(player->dwTxtFileNo);
    marketEquipmentDiagnostic.playerLevel = D2COMMON_GetUnitStat(player, STAT_LEVEL, 0);
    marketEquipmentDiagnostic.playerClass = playerClass;
    if (depth < 1 || playerClass < 0 || playerClass > 6)
        return MarketEquipmentFailure("invalid_player_class_or_depth");
    DWORD* seed = MarketStoreSeed(game);
    if (!seed) return MarketEquipmentFailure("invalid_market_seed");
    if (role == MerchantQuality::Merchant::Gheed)
        return FillGheedStock(game, npc, playerClass);
    const int itemLevel = MerchantQuality::StockItemLevel(depth);
    const auto& zone = zoneSlots[runStage.load(std::memory_order_acquire)];
    if (zone.absoluteDepth == 2 && !StockStarterBases(game, npc, itemLevel, role)) return false;
    const auto& uber = zone.uberOffer;
    if (!UberMarket::Stock(uber, npc->dwUnitId, npc->dwTxtFileNo, [&](DWORD code) -> DWORD {
        UnitAny* stock = CreateMarketStockItem(game, npc, code, 2, itemLevel, depth);
        if (!stock) return 0;
        ++marketEquipmentDiagnostic.totalPlaced;
        return stock->dwUnitId;
    })) return MarketEquipmentFailure("uber_placement_failed");
    if (!StockMarketEssence(game, npc, itemLevel, depth)) return false;
    std::array<MarketRoleCandidate, 2048> candidates;
    std::array<std::array<unsigned, 2048>, 4> pageIndices;
    std::array<unsigned, 4> pageCounts{};
    unsigned totalCandidates = 0;
    const int jewelTab = MerchantQuality::StoreTab(role, MerchantQuality::Category::Jewel);
    int jewelDraw = -1;
    for (int baseId = 0;
         baseId < stockMarketBases->nItemsTxtRecordCount; ++baseId) {
        MarketRoleCandidate candidate{};
        if (!MarketRoleCandidateForBase(stockMarketBases, stockMarketTypes,
                baseId, itemLevel, depth, playerClass, role, candidate))
            continue;
        const int tab = MerchantQuality::StoreTab(role, candidate.category);
        if (tab < 0 || tab >= static_cast<int>(pageCounts.size())) continue;
        const unsigned page = static_cast<unsigned>(tab);
        if (totalCandidates == candidates.size() ||
            pageCounts[page] == pageIndices[page].size())
            return MarketEquipmentFailure("candidate_capacity_exceeded");
        if (candidate.category == MerchantQuality::Category::Jewel)
            jewelDraw = static_cast<int>(pageCounts[page]);
        candidates[totalCandidates] = candidate;
        pageIndices[page][pageCounts[page]++] = totalCandidates++;
    }
    marketEquipmentDiagnostic.rewardEligible = totalCandidates;
    for (unsigned page = 0; page < pageCounts.size(); ++page) {
        const unsigned count = pageCounts[page];
        marketEquipmentDiagnostic.page = page;
        marketEquipmentDiagnostic.eligible = count;
        marketEquipmentDiagnostic.placed = 0;
        if (!count) continue;
        unsigned freeCells = 0;
        UnitAny** cells = nullptr;
        if (!MarketGridFreeCells(npc->pInventory, page, freeCells, cells)) return false;
        const bool freshJewelry = freeCells == 100 && static_cast<int>(page) ==
            MerchantQuality::StoreTab(role, MerchantQuality::Category::Jewelry);
        marketEquipmentDiagnostic.freeCells = freeCells;
        if (!freeCells) continue;
        const bool equipmentPage = [&]() {
            for (unsigned i = 0; i < count; ++i) {
                const auto category = candidates[pageIndices[page][i]].category;
                if (MerchantQuality::IsEquipment(category) ||
                    MerchantQuality::IsSocketableBase(category)) return true;
            }
            return false;
        }();
        const unsigned target = equipmentPage ? freeCells : (std::min)(20u, count);
        unsigned placed = 0;
        unsigned remainingCandidates = count;
        bool normalPlaced = false, superiorPlaced = false;
        while (remainingCandidates && placed < target && freeCells) {
            // Reserve one eligible jewel before filling the shared gems tab.
            const int draw = placed == 0 && remainingCandidates == count &&
                static_cast<int>(page) == jewelTab && jewelDraw >= 0 ? jewelDraw :
                MarketNativeRandom(seed, 0, static_cast<int>(remainingCandidates));
            if (draw < 0 || static_cast<unsigned>(draw) >= remainingCandidates)
                return MarketEquipmentFailure("invalid_market_random");
            const MarketRoleCandidate& candidate = candidates[pageIndices[page][draw]];
            int quality = candidate.quality;
            if (MerchantQuality::IsSocketableBase(candidate.category)) {
                int randomQuality = 2;
                if (candidate.superiorAllowed && normalPlaced && superiorPlaced) {
                    randomQuality = MarketNativeRandom(seed, 2, 4);
                    if (randomQuality < 2 || randomQuality > 3) return false;
                }
                quality = MerchantQuality::SocketableBaseQuality(
                    normalPlaced, superiorPlaced, candidate.superiorAllowed,
                    randomQuality);
            } else if (candidate.rareAllowed) {
                const int roll = MarketNativeRandom(seed, 0, 100);
                if (roll < 0 || roll >= 100)
                    return MarketEquipmentFailure("invalid_market_random");
                if (static_cast<unsigned>(roll) < MerchantQuality::ShopRarePercent(depth))
                    quality = 6;
            }
            if (!CreateMarketStockItem(game, npc, candidate.code,
                    quality, itemLevel, depth)) {
                // A failed rare roll must not eliminate the only eligible
                // base on an empty page. Its magic quality was prevalidated.
                if (placed || quality != 6 || !CreateMarketStockItem(game, npc,
                        candidate.code, candidate.quality, itemLevel, depth)) {
                    std::swap(pageIndices[page][draw], pageIndices[page][--remainingCandidates]);
                    continue;
                }
                quality = candidate.quality;
            }
            if (equipmentPage)
                remainingCandidates = count;
            else
                std::swap(pageIndices[page][draw], pageIndices[page][--remainingCandidates]);
            if (quality == 2) normalPlaced = true;
            if (quality == 3) superiorPlaced = true;
            unsigned remaining = 0;
            if (!MarketGridFreeCells(npc->pInventory, page, remaining, cells))
                return false;
            if (remaining >= freeCells)
                return MarketEquipmentFailure("item_did_not_occupy_page");
            freeCells = remaining;
            marketEquipmentDiagnostic.placed = ++placed;
            ++marketEquipmentDiagnostic.totalPlaced;
        }
        if (freshJewelry && placed && !ArrangeMarketJewelry(cells, itemLevel))
            return false;
        if ((equipmentPage ? freeCells != 0 : placed < target) &&
            marketEquipmentDiagnostic.unfillablePage == 255) {
            marketEquipmentDiagnostic.unfillablePage = page;
            marketEquipmentDiagnostic.unfillableFreeCells = freeCells;
            marketEquipmentDiagnostic.status = "no_candidate_fits";
        }
    }
    if (!marketEquipmentDiagnostic.totalPlaced)
        return MarketEquipmentFailure(totalCandidates ? "no_stock_placed" : "no_eligible_stock");
    marketEquipmentDiagnostic.status =
        marketEquipmentDiagnostic.unfillablePage == 255 ?
            "completed" : "completed_partial_grid";
    return true;
}
bool ConsiderRewardBaseId(int baseId, std::minstd_rand& random,
    unsigned& eligible, int& selectedBase, unsigned tickets) {
    eligible += tickets;
    if (random() % eligible >= tickets) return false;
    selectedBase = baseId;
    return true;
}
int NamedRewardDepth(int itemLevel) {
    const int area = runStage.load(std::memory_order_acquire);
    return area > 0 && area < 255 && zoneSlots[area].depth > 0 ?
        zoneSlots[area].depth : itemLevel;
}
struct NamedRewardPool {
    Pending& reward;
    std::minstd_rand& random;
    const D2ItemDataTbl& bases;
    const sgptDataTable& records;
    int itemLevel, playerLevel;
    RoguelikeLoot::BaseKind kind;
    int charmSize;
    RoguelikeLoot::NamedRewardSource source;
    const int depth = NamedRewardDepth(itemLevel);
    const bool uniqueEquipment = reward.quality == 7 &&
        kind == RoguelikeLoot::BaseKind::Equipment &&
        source != RoguelikeLoot::NamedRewardSource::Other;
    std::uint64_t totalWeight = 0;

    bool StackableEquipment(int index, const ItemsTxt& base) const {
        const std::string_view type(records.pItemsTypeTxt[base.nType].szCode, 4);
        if (index < bases.nWeaponsTxtRecordCount)
            return type == "tkni" || type == "taxe" || type == "jave" || type == "ajav";
        // Quivers are equippable but live in Misc, not Weapons or Armor.
        return index >= bases.nWeaponsTxtRecordCount + bases.nArmorTxtRecordCount &&
            (type == "bowq" || type == "xboq");
    }

    // RewardTables authenticated both ranges. Match all four bytes: PD2
    // includes distinct item codes sharing their first three characters.
    int MatchingRewardBase(DWORD code) const {
        int index = -1;
        const ItemsTxt* base = D2COMMON_GetItemTextFromItemCode(code, &index);
        if (index < 0 || index >= bases.nItemsTxtRecordCount ||
            base != bases.pItemsTxt + index || base->dwcode != code ||
            base->nType >= records.dwItemsTypeRecs ||
            !RewardBaseRowEligible(*base, itemLevel, playerLevel, false, kind, uniqueEquipment))
            return -1;
        if (base->bstackable) return StackableEquipment(index, *base) ? index : -1;
        return RewardBaseEligible(bases, *base, index, false, 0, kind, charmSize) ? index : -1;
    }

    template <class Row>
    bool Consider(const Row& row, int id, std::uint64_t weight) {
        if (!weight || !RoguelikeLoot::RewardNamedLevelsEligible(
                row.wLvl, row.wLvlReq, itemLevel, playerLevel,
                source == RoguelikeLoot::NamedRewardSource::Dedicated))
            return false;
        const int index = MatchingRewardBase(row.dwCode);
        if (index < 0) return false;
        const ItemsTxt& base = bases.pItemsTxt[index];
        weight *= RoguelikeLoot::NamedLevelWeight(depth, base.blevel, row.wLvl);
        if (reward.quality == 7) {
            // Equal-rarity uniques: normal / exceptional / elite = 4 / 2 / 1.
            weight *= base.dwcode == base.dwultracode ? 1 :
                base.dwcode == base.dwubercode ? 2 : 4;
        }
        // Weighted reservoir: retain each row in proportion to its tickets
        // without allocating a pool or truncating DWORD rarities.
        totalWeight += weight;
        if (weight != totalWeight &&
            std::uniform_int_distribution<std::uint64_t>(1, totalWeight)(random) > weight)
            return true; // Eligible even if this ticket lost the reservoir draw.
        reward.baseId = index;
        reward.uniqueId = reward.quality == 7 ? id : -1;
        reward.setId = reward.quality == 5 ? id : -1;
        return true;
    }

    void SelectUniques(const int* excludedIds, unsigned excludedCount) {
        for (unsigned i = 0; i < records.dwUniqItemsRecs; ++i) {
            const UniqueItemsTxt& row = records.pUniqueItemsTxt[i];
            if (!(row.dwUniqueItemFlags & 1) ||
                RoguelikeLoot::WssUniqueIdExcluded(
                    static_cast<int>(i), excludedIds, excludedCount))
                continue;
            // Only grand charms enter the ordinary unique pool. Small and
            // large uniques are trophies or the run's scripted Tome.
            if (kind == RoguelikeLoot::BaseKind::Charm &&
                !RoguelikeLoot::RewardSpecialBaseCode(row.szCode, kind, 3))
                continue;
            // S14's blank Embersworn rarity compiles to zero, as do explicit
            // zeroes on event items. Never promote those other rows.
            DWORD rarity = row.dwRarity;
            if (!rarity && uniqueEquipment &&
                !memcmp(row.szName, "Embersworn", sizeof("Embersworn")) &&
                !memcmp(row.szCode, "obd", 3) && (row.szCode[3] == ' ' || !row.szCode[3]))
                rarity = 1;
            Consider(row, static_cast<int>(i), std::uint64_t(rarity) *
                RoguelikeLoot::UniqueChaseWeight({row.szName, sizeof(row.szName)}));
        }
    }

    bool Select(const int* excludedIds, unsigned excludedCount) {
        if (reward.quality == 7) {
            if (!records.dwUniqItemsRecs || records.dwUniqItemsRecs > 32768 ||
                !Readable(records.pUniqueItemsTxt,
                    size_t(records.dwUniqItemsRecs) * sizeof(UniqueItemsTxt)))
                return false;
            SelectUniques(excludedIds, excludedCount);
            if (!totalWeight && excludedCount) SelectUniques(nullptr, 0);
            return totalWeight != 0;
        }
        return SelectSets();
    }

    bool SelectSets() {
        if (!records.dwSetItemsRecs || records.dwSetItemsRecs > 32768 ||
            !records.dwSetsRecs || records.dwSetsRecs > 32768 ||
            !Readable(records.pSetItemsTxt,
                size_t(records.dwSetItemsRecs) * sizeof(SetItemsTxt)))
            return false;
        RoguelikeLoot::SetDiscoveries started;
        for (unsigned i = 0; i < records.dwSetItemsRecs; ++i) {
            const auto family = records.pSetItemsTxt[i].nSetId;
            if (runSetPieces[i] && family < records.dwSetsRecs) started.set(family);
        }
        // Defer duplicates until we know which families have a legal missing
        // piece. A level-locked sibling must not suppress an entire family.
        const bool protect = source == RoguelikeLoot::NamedRewardSource::Dedicated;
        RoguelikeLoot::SetDiscoveries missing;
        for (unsigned i = 0; i < records.dwSetItemsRecs; ++i) {
            const SetItemsTxt& row = records.pSetItemsTxt[i];
            if (row.nSetId >= records.dwSetsRecs || (protect && runSetPieces[i])) continue;
            const bool sibling = started[row.nSetId] && !runSetPieces[i];
            if (Consider(row, static_cast<int>(i), std::uint64_t(row.dwRarity) * (sibling ? 2 : 1)) && sibling)
                missing.set(row.nSetId);
        }
        if (protect && started.any()) for (unsigned i = 0; i < records.dwSetItemsRecs; ++i) {
            if (!runSetPieces[i]) continue;
            const auto& row = records.pSetItemsTxt[i];
            if (row.nSetId < records.dwSetsRecs && !missing[row.nSetId])
                Consider(row, static_cast<int>(i), row.dwRarity);
        }
        return totalWeight != 0;
    }
};
// One reservoir over distinct compiled types, one over the selected type's
// bases. A type can enter only on its first row, so we never miss a base.
struct RareBasePool {
    std::bitset<32768> seen;
    unsigned typeCount = 0, baseCount = 0;
    int band = -1, selectedType = -1, selectedBase = -1;

    void Consider(int base, int type, int levelBand, std::minstd_rand& random) {
        if (levelBand < band) return;
        if (levelBand > band) {
            if (typeCount) seen.reset();
            typeCount = 0;
            band = levelBand;
        }
        const auto choose = [&](unsigned count) {
            return count == 1 || std::uniform_int_distribution<unsigned>(1, count)(random) == 1;
        };
        if (!seen[type]) {
            seen.set(type);
            if (!choose(++typeCount)) return;
            selectedType = type;
            baseCount = 0;
        }
        if (type == selectedType && choose(++baseCount)) selectedBase = base;
    }
};
void SelectOrdinaryRewardBases(Pending& reward, const D2ItemDataTbl* bases,
    const sgptDataTable* records, int itemLevel, int playerLevel,
    bool starter, int sockets, RoguelikeLoot::BaseKind kind,
    int charmSize, std::minstd_rand& random, unsigned& eligible) {
    const int preferredFloor = RoguelikeLoot::RewardBaseLevelFloor(
        itemLevel, 99, kind == RoguelikeLoot::BaseKind::Equipment, starter);
    std::optional<RareBasePool> rare;
    if (RoguelikeLoot::RollOrdinaryTypeFirst(reward.quality, itemLevel, sockets))
        rare.emplace();
    int highestEligibleLevel = -1;
    int highestEligibleBase = -1;
    int preferredBase = -1;
    unsigned highestEligible = 0;
    unsigned preferredEligible = 0;
    for (int base = 0; base < bases->nItemsTxtRecordCount; ++base) {
        const ItemsTxt& row = bases->pItemsTxt[base];
        if (row.nType >= records->dwItemsTypeRecs ||
            !RewardBaseRowEligible(row, itemLevel, playerLevel, starter, kind) ||
            !RewardBaseEligible(*bases, row, base, starter, sockets, kind, charmSize))
            continue;
        const unsigned maximum = sockets ? MaximumNativeSockets(bases, records, base, itemLevel) : 0;
        if (maximum < static_cast<unsigned>(sockets) ||
            !RewardQualityAllowed(bases, records, base, reward.quality))
            continue;
        const int baseLevel = row.blevel;
        if (rare) {
            // All preferred levels tie; otherwise only the highest level wins.
            rare->Consider(base, row.nType, (std::min)(baseLevel, preferredFloor), random);
            continue;
        }
        const unsigned tickets = sockets ? RoguelikeLoot::SocketBaseTickets(itemLevel, maximum,
            std::string_view(records->pItemsTypeTxt[row.nType].szCode, 4)) : 1;
        if (baseLevel > highestEligibleLevel) {
            highestEligibleLevel = baseLevel;
            highestEligible = 0;
        }
        if (baseLevel == highestEligibleLevel)
            ConsiderRewardBaseId(
                base, random, highestEligible, highestEligibleBase, tickets);
        if (baseLevel >= preferredFloor)
            ConsiderRewardBaseId(
                base, random, preferredEligible, preferredBase, tickets);
    }
    eligible = rare ? rare->typeCount : (preferredEligible ? preferredEligible : highestEligible);
    if (eligible) {
        reward.baseId = rare ? rare->selectedBase : (preferredEligible ? preferredBase : highestEligibleBase);
        reward.uniqueId = -1;
        reward.setId = -1;
    }
}
bool SelectReward(Pending& reward, int itemLevel, int playerLevel, bool starter,
    DWORD entropy, int sockets = 0,
    RoguelikeLoot::BaseKind kind = RoguelikeLoot::BaseKind::Equipment,
    int charmSize = 0, int* maximumSockets = nullptr,
    const int* excludedUniqueIds = nullptr, unsigned excludedUniqueCount = 0,
    RoguelikeLoot::NamedRewardSource source = RoguelikeLoot::NamedRewardSource::Other) {
    D2ItemDataTbl* bases = nullptr;
    sgptDataTable* records = nullptr;
    if (!RewardLevelsValid(itemLevel, playerLevel) || !RewardTables(bases, records))
        return false;
    std::minstd_rand random(entropy ? entropy : 1);
    if (reward.quality == 7 || reward.quality == 5) {
        NamedRewardPool pool{reward, random, *bases, *records, itemLevel,
            playerLevel, kind, charmSize, source};
        if (!pool.Select(excludedUniqueIds, excludedUniqueCount)) return false;
    } else {
        unsigned eligible = 0;
        const int requestedQuality = reward.quality;
        for (unsigned attempt = 0;; ++attempt) {
            const int quality = RoguelikeLoot::RewardQualityAttempt(
                requestedQuality, attempt, sockets != 0, starter);
            if (quality < 0) return false;
            reward.quality = quality;
            reward.baseId = -1;
            SelectOrdinaryRewardBases(reward, bases, records, itemLevel,
                playerLevel, starter, sockets, kind, charmSize, random, eligible);
            if (eligible) break;
        }
    }
    const unsigned maximum = sockets ?
        MaximumNativeSockets(bases, records, reward.baseId, itemLevel) : 0;
    if (maximumSockets) *maximumSockets = static_cast<int>(maximum);
    return !sockets || maximum != 0;
}
enum class RunMaterial : BYTE { Gem, Rune };
bool RemoveRolledItem(void* game, UnitAny* player, UnitAny* item);
unsigned naturalEquipmentCalls = 0;
unsigned naturalEquipmentForced = 0, naturalEquipmentRejected = 0;
int naturalEquipmentQuality = 0, naturalEquipmentBase = 0;
int RunDropArea(Drop* drop) {
    if (!Readable(drop, sizeof(Drop)) || !drop->unit ||
        !Readable(drop->unit, sizeof(UnitAny)) ||
        drop->unit->dwType != UNIT_MONSTER ||
        !Readable(drop->unit->pPath, sizeof(Path)) ||
        !Readable(drop->unit->pPath->pRoom1, sizeof(Room1)) ||
        !Readable(drop->unit->pPath->pRoom1->pRoom2, sizeof(Room2)) ||
        !Readable(drop->unit->pPath->pRoom1->pRoom2->pLevel, sizeof(Level)))
        return -1;
    return drop->unit->pPath->pRoom1->pRoom2->pLevel->dwLevelNo;
}
bool UrnPackMember(int level, const UnitAny* unit);
bool RoguelikeMonsterDropContext(void* game, Drop* drop, int& area) {
    if (!game || game != runGame.load(std::memory_order_acquire) ||
        !Readable(drop, sizeof(Drop)) || drop->game != game ||
        drop->spawnType != ITEM_MODE_ON_GROUND)
        return false;
    area = RunDropArea(drop);
    if (area < 13 || area >= 255 ||
        runStage.load(std::memory_order_acquire) != area)
        return false;
    if (area == 20) return true;
    return zoneSlots[area].configured &&
        (zoneSlots[area].kind == Pending::ZoneKind::Monster ||
         zoneSlots[area].kind == Pending::ZoneKind::Boss ||
         (zoneSlots[area].kind == Pending::ZoneKind::EvilUrns && UrnPackMember(area, drop->unit)));
}
bool DesignatedBossDrop(int area, const UnitAny* monster) {
    return monster && runBossUnit[area] &&
        monster->dwUnitId == runBossUnit[area];
}
bool RoguelikeOwnedChestDropContext(void* game, Drop* drop, int& area) {
    if (!game || game != runGame.load(std::memory_order_acquire) ||
        !Readable(drop, sizeof(Drop)) || drop->game != game ||
        drop->spawnType != ITEM_MODE_ON_GROUND ||
        !Readable(drop->unit, sizeof(UnitAny)) ||
        drop->unit->dwType != UNIT_OBJECT || drop->unit->dwTxtFileNo != 397)
        return false;
    area = runStage.load(std::memory_order_acquire);
    if (area < 13 || area >= 255 || !zoneSlots[area].configured ||
        (zoneSlots[area].kind != Pending::ZoneKind::Chest &&
         zoneSlots[area].kind != Pending::ZoneKind::Shrine) ||
        !PortalArea(runPlayer, area))
        return false;
    for (const DWORD chestId : runChestIds[area])
        if (chestId && chestId == drop->unit->dwUnitId) return true;
    return false;
}
bool ItemTypeAncestry(const sgptDataTable* records, WORD root,
    std::array<WORD, 64>& types, unsigned& count) {
    if (!records || !records->pItemsTypeTxt ||
        !records->dwItemsTypeRecs || records->dwItemsTypeRecs > 32768 ||
        root >= records->dwItemsTypeRecs)
        return false;
    types.fill(0);
    types[0] = root;
    count = 1;
    for (unsigned at = 0; at < count; ++at) {
        if (types[at] >= records->dwItemsTypeRecs ||
            !Readable(&records->pItemsTypeTxt[types[at]],
                sizeof(D2ItemTypesTxt)))
            return false;
        const D2ItemTypesTxt& row = records->pItemsTypeTxt[types[at]];
        const WORD parents[2] = {row.nEquiv1, row.nEquiv2};
        for (const WORD parent : parents) {
            if (!parent) continue;
            bool visited = false;
            for (unsigned index = 0; index < count; ++index)
                visited = visited || types[index] == parent;
            if (visited) continue;
            if (count == types.size()) return false;
            types[count++] = parent;
        }
    }
    return true;
}
bool RewardBaseIsPotion(const D2ItemDataTbl* bases,
    const sgptDataTable* records, int baseId) {
    if (!bases || baseId < 0 ||
        baseId >= bases->nItemsTxtRecordCount)
        return false;
    const ItemsTxt& base = bases->pItemsTxt[baseId];
    std::array<WORD, 64> types{};
    unsigned count = 0;
    if (!ItemTypeAncestry(records, base.nType, types, count)) return false;
    for (unsigned index = 0; index < count; ++index)
        if (!memcmp(records->pItemsTypeTxt[types[index]].szCode,
                "poti", 4))
            return true;
    return false;
}
unsigned EquipmentQualityRoll(DWORD entropy) {
    std::minstd_rand random(entropy ? entropy : 1);
    return static_cast<unsigned>(random()) % RoguelikeLoot::kBasisPoints;
}
int RunMagicFind(UnitAny* player) {
    return static_cast<int>(D2COMMON_GetUnitStat(player, 80, 0));
}
unsigned MapRewardBonusBP(int level, bool designatedBoss) {
    const ZoneSlot& zone = zoneSlots[level];
    return zone.absoluteDepth > 1 && zone.kind == Pending::ZoneKind::Monster &&
        !designatedBoss ? zone.affixes.rewardBonusBP : 0u;
}
bool RollFocusedReward(Pending::RewardFocus focus, UnitAny* player,
    std::minstd_rand& random, unsigned rewardBonusBP, int depth, unsigned scaleBP = 0) {
    if (!RoguelikeLoot::SparseFocus(focus)) return true;
    return random() % RoguelikeLoot::kBasisPoints <
        RoguelikeLoot::FocusChance(focus, RunMagicFind(player), rewardBonusBP, scaleBP, depth);
}
int RunEquipmentQuality(const ZoneSlot& zone, DWORD seed, bool starter, unsigned rewardBonusBP) {
    if (starter) return 4;
    // Rare maps dominate late runs. A guaranteed rare floor would erase
    // both the depth curve and any value of Magic Find on those maps.
    const int mapMF = zone.affixes.quality == RoguelikeAffixes::Quality::Rare ? 50 : 0;
    return RoguelikeLoot::EquipmentDropQuality(zone.absoluteDepth, EquipmentQualityRoll(seed),
        RunMagicFind(runPlayer) + mapMF, rewardBonusBP);
}
bool RetainCombatItem(std::minstd_rand* random) {
    return !random || RoguelikeLoot::KeepCombatDrop(false, (*random)() % RoguelikeLoot::kBasisPoints);
}
UnitAny* NativeCombatDrop(void* game, Drop* drop, int flags, bool designatedBoss,
    bool focusedGear, unsigned scaleBP, int absoluteDepth, bool* omitted = nullptr) {
    static thread_local std::minstd_rand random(
        GetTickCount() ^ GetCurrentThreadId());
    if ((focusedGear && !RoguelikeLoot::KeepFocusedGearRoll(random(),
            RoguelikeLoot::DropKind::Equipment, scaleBP, absoluteDepth)) ||
        !RetainCombatItem(designatedBoss ? nullptr : &random)) {
        if (omitted) *omitted = true;
        return nullptr;
    }
    return originalNaturalDrop(game, drop, flags);
}
bool SuppressNativeExclusive(const Drop& drop, std::string_view code) {
    if (drop.quality != 7) return false;
    const char* name = RoguelikeBosses::ExclusiveName(code);
    if (!name) return false;
    // Native event drops can have a non-monster anchor. Block an eligible
    // unpinned roll, but don't suppress an explicit Giantskull on the same uh9.
    if (drop.uniqueIndex <= 0) return drop.level >= RoguelikeBosses::kExclusiveLevel;
    const auto* records = Tables();
    const DWORD index = static_cast<DWORD>(drop.uniqueIndex - 1);
    if (!records || index >= records->dwUniqItemsRecs || records->dwUniqItemsRecs > 32768 ||
        !Readable(records->pUniqueItemsTxt, records->dwUniqItemsRecs * sizeof(UniqueItemsTxt)))
        return true;
    const auto& row = records->pUniqueItemsTxt[index];
    return std::string_view(row.szName, strnlen_s(row.szName, sizeof(row.szName))) == name;
}
bool SuppressRunBossEventDrop(void* game, const Drop& drop, const ItemsTxt& base) {
    if (!game || game != runGame.load(std::memory_order_acquire) ||
        drop.game != game || drop.spawnType != ITEM_MODE_ON_GROUND) return false;
    const unsigned length = base.szCode[3] && base.szCode[3] != ' ' ? 4u : 3u;
    const std::string_view code(base.szCode, length);
    if (SuppressNativeExclusive(drop, code)) return true;
    if (RoguelikeEssences::Mask(base.dwcode)) return true; // Only the primary's settled roll.
    if (RoguelikeUberSources::EarnedOnly(code)) return true;
    const int level = runStage.load(std::memory_order_acquire);
    if (level < 13 || level > 254 || !BossZone(zoneSlots[level].kind)) return false;
    return RoguelikeBosses::SuppressNativeEventReward(
        zoneSlots[level].selectedClassId, code, drop.quality);
}

// The Normal treasure class still supplies low bases even after the monster
// is scaled. Preserve named picks and upgrade eligible bases and consumables.
void ScaleNativeTreasure(Drop& drop, const ItemsTxt& base, int level) {
    D2ItemDataTbl* bases = nullptr;
    sgptDataTable* records = nullptr;
    if (!RewardTables(bases, records) || base.bquest) return;
    const int misc = bases->nWeaponsTxtRecordCount + bases->nArmorTxtRecordCount;
    if (drop.baseId < misc) {
        drop.level = (std::min)(99, (std::max)(level, drop.level));
        // Named and forced items carry identity or durability tied to that base.
        if (drop.force || drop.uniqueIndex > 0 || drop.quality == 5 || drop.quality == 7 ||
            base.bunique || base.blevel >= RoguelikeLoot::RewardBaseLevelFloor(drop.level, 99, true, false))
            return;
        Pending reward;
        reward.quality = drop.quality;
        std::minstd_rand random(drop.seed ^ drop.itemSeed ^
            (static_cast<DWORD>(drop.baseId) * 2654435761u));
        unsigned eligible = 0;
        SelectOrdinaryRewardBases(reward, bases, records, drop.level, drop.level,
            false, 0, RoguelikeLoot::BaseKind::Equipment, 0, random, eligible);
        if (eligible) drop.baseId = reward.baseId;
        return;
    }
    char code[4];
    memcpy(code, base.szCode, sizeof(code));
    if (code[3] != ' ' && code[3] != '\0') return;
    if ((code[0] == 'h' || code[0] == 'm') && code[1] == 'p' &&
        code[2] >= '1' && code[2] <= '5') {
        // Potion table levels are zero. Raise the minimum one grade per ten floors.
        code[2] = (std::max)(code[2], static_cast<char>('1' + (std::min)(4, (level - 1) / 10)));
    } else if (!memcmp(code, "rvs", 3) && level >= 65) {
        code[2] = 'l';
    } else {
        if (level > drop.level && (RoguelikeLoot::RewardSpecialBaseCode(code, RoguelikeLoot::BaseKind::Jewelry, 0) ||
            RoguelikeLoot::RewardSpecialBaseCode(code, RoguelikeLoot::BaseKind::Charm, 0) ||
            RoguelikeLoot::RewardSpecialBaseCode(code, RoguelikeLoot::BaseKind::Jewel, 0)))
            drop.level = level;
        return;
    }
    drop.level = (std::max)(level, drop.level);
    if (code[2] == base.szCode[2]) return;
    DWORD target;
    memcpy(&target, code, sizeof(target));
    int id = -1;
    const ItemsTxt* potion = D2COMMON_GetItemTextFromItemCode(target, &id);
    if (id >= misc && id < bases->nItemsTxtRecordCount &&
        potion == bases->pItemsTxt + id && potion->dwcode == target && !potion->bquest)
        drop.baseId = id;
}
UnitAny* RollNaturalDrop(void* game, Drop* drop, int flags, const ItemsTxt* base) {
    // The pinned data revision still contains the legacy potion treasure
    // classes. Suppress only the shelved elixirs, not other potion/Edict rolls.
    if (base && base->szCode[0] == 'r' &&
        RoguelikeAura::FindByCode(base->szCode)) return nullptr;
    if (base && MerchantQuality::IsSkeletonKeyCode(base->dwcode) &&
        game && game == runGame.load(std::memory_order_acquire)) return nullptr;
    if (base && SuppressRunBossEventDrop(game, *drop, *base)) return nullptr;
    int chestArea = 0;
    if (RoguelikeOwnedChestDropContext(game, drop, chestArea))
        return nullptr; // All owned chest rewards are placed by settlement.
    int area = -1;
    const bool monsterDrop = RoguelikeMonsterDropContext(game, drop, area);
    // A boss or event treasure class can emit unanchored picks. Only touch
    // ground creations inside that roll, never a player's cursor transfer.
    if (base && (monsterDrop || (treasureClassDepth && game && drop->game == game &&
            game == runGame.load() && drop->spawnType == ITEM_MODE_ON_GROUND))) {
        const int active = monsterDrop ? area : runStage.load();
        if (active >= 13 && active < 255 && zoneSlots[active].configured) {
            const auto& zone = zoneSlots[active];
            const int previous = drop->baseId;
            ScaleNativeTreasure(*drop, *base, RoguelikeLoot::RewardItemLevel(
                zone.configuredRow.wMonLvl[0], zone.depth, zone.testOnly));
            if (previous != drop->baseId) base = D2COMMON_GetItemText(drop->baseId);
        }
    }
    if (!monsterDrop || zoneSlots[area].kind == Pending::ZoneKind::EvilUrns)
        return originalNaturalDrop(game, drop, flags);
    if (area == 20 && runRootLevel == 20) return nullptr;
    if (zoneSlots[area].replayCombat) return nullptr;
    // The engine rolls a second treasure class independently of OnNaturalKill.
    // Never let it bypass the focus, rune weights or scripted trophy selector.
    if (!base || base->bunique || drop->quality == 5 || drop->quality == 7 ||
        RoguelikeLoot::NativeRuneCode(base->szCode)) return nullptr;
    if (BossZone(zoneSlots[area].kind) &&
        runBossDefeats[area].Contains(drop->unit->dwUnitId))
        return originalNaturalDrop(game, drop, flags);
    const bool firstZone = zoneSlots[area].absoluteDepth == 1;
    const bool monsterZone = zoneSlots[area].configured &&
        zoneSlots[area].kind == Pending::ZoneKind::Monster;
    const bool combatZone = monsterZone ||
        (zoneSlots[area].configured && BossZone(zoneSlots[area].kind));
    if (combatZone &&
        zoneSlots[area].reward != Pending::RewardFocus::Equipment)
        return nullptr;
    D2ItemDataTbl* bases = nullptr;
    sgptDataTable* records = nullptr;
    const bool equipment = drop->baseId >= 0 && RewardTables(bases, records) &&
        drop->baseId < bases->nWeaponsTxtRecordCount + bases->nArmorTxtRecordCount;
    if (monsterZone && !equipment &&
        (RoguelikeLoot::RewardSpecialBaseCode(base->szCode, RoguelikeLoot::BaseKind::Jewelry, 0) ||
         RoguelikeLoot::RewardSpecialBaseCode(base->szCode, RoguelikeLoot::BaseKind::Charm, 0) ||
         RoguelikeLoot::RewardSpecialBaseCode(base->szCode, RoguelikeLoot::BaseKind::Jewel, 0)))
        return nullptr;
    if (!equipment || (!monsterZone && !firstZone))
        return NativeCombatDrop(game, drop, flags,
            DesignatedBossDrop(area, drop->unit), equipment, 0, zoneSlots[area].absoluteDepth);
    ++naturalEquipmentCalls;
    naturalEquipmentQuality = drop->quality;
    naturalEquipmentBase = drop->baseId;
    const bool designatedBoss = DesignatedBossDrop(area, drop->unit);
    const unsigned scaleBP = designatedBoss ? 0 : zoneSlots[area].lootScaleBP;
    int quality = RunEquipmentQuality(zoneSlots[area], drop->seed, firstZone,
        MapRewardBonusBP(area, designatedBoss));
    if (!RewardQualityAllowed(bases, records, drop->baseId, quality)) {
        if (quality != 6 || !RewardQualityAllowed(bases, records, drop->baseId, 4))
            return NativeCombatDrop(game, drop, flags, designatedBoss, true, scaleBP,
                zoneSlots[area].absoluteDepth);
        quality = 4;
    }
    ++naturalEquipmentForced;
    drop->quality = quality;
    bool omitted = false;
    UnitAny* item = NativeCombatDrop(game, drop, flags, designatedBoss, true, scaleBP,
        zoneSlots[area].absoluteDepth, &omitted);
    if (!item) {
        if (!omitted) ++naturalEquipmentRejected;
        return nullptr;
    }
    return item;
}
// One synchronous +AFCE0 -> +11980 -> +11490 constructor call. Consume
// before entering PD2 so nested creates (including runes) cannot match it.
struct HireConstruction {
    UnitAny* owner;
    int baseId, depth;
    const RoguelikeInvaders::HeroPiece& piece;
    WORD affixes[6]{};
    UnitAny* created = nullptr;
    const char* stage = "MonEquip dispatch";
};
thread_local HireConstruction* constructingHire = nullptr;
UnitAny* BuildHirePiece(void* game, Drop* drop, int flags, HireConstruction& request);
UnitAny* __stdcall NaturalDropHook(void* game, Drop* drop, int flags) {
    if (constructingHire && drop && drop->game == game && drop->spawnType == ITEM_MODE_ON_CURSOR &&
        drop->unit == constructingHire->owner && drop->baseId == constructingHire->baseId) {
        auto* request = constructingHire;
        constructingHire = nullptr;
        return request->created = BuildHirePiece(game, drop, flags, *request);
    }
    // Includes summoned adds and native event drops without a monster anchor.
    // Scripted rewards use the original constructor; cursor transfers stay native.
    if (drop && drop->spawnType == ITEM_MODE_ON_GROUND && drop->game == game &&
        ActiveUberTristram(game)) return nullptr;
    if (SuppressTreasureFallenDrop(game, drop)) return nullptr;
    const ItemsTxt* base = drop && drop->baseId >= 0 ?
        D2COMMON_GetItemText(drop->baseId) : nullptr;
    UnitAny* item = RollNaturalDrop(game, drop, flags, base);
    // Native player transfers construct in cursor mode. Scripted Treasure uses
    // the original constructor directly with its already scaled exact amount.
    if (item && base && !memcmp(base->szCode, "gld ", 4) &&
        drop->spawnType == ITEM_MODE_ON_GROUND && item->dwMode == ITEM_MODE_ON_GROUND &&
        game && game == drop->game && game == runGame.load(std::memory_order_acquire)) {
        if (treasureClassDepth) pendingNativeGold.push_back(item);
        else ScaleNativeGold(item);
    }
    return item;
}
#include "RoguelikeWssCorruption.h"
void ReportRunDropFailure(void* game, UnitAny* player, const json& failure) {
    ++runDropFailureCount;
    runDropError = failure.value("error", std::string("reward creation failed"));
    const bool uncertain = failure.value("cleanup_uncertain", false);
    if (uncertain) runError = "reward cleanup uncertain: " + runDropError;
    const char* text = uncertain ?
        "A reward could not be safely removed; the run has stopped." :
        "A reward could not be created; the run will continue.";
    BYTE message[128] = {0x15, 1, 0};
    const size_t length = strlen(text);
    memcpy(message + 3, text, length);
    originalChat(game, player, message, static_cast<int>(length + 4));
}
// Locate the dedicated normal-quality charm base without touching unique rows.
json DropTome(void* game, UnitAny* player, UnitAny* zombie,
    int itemLevel, DWORD entropy) {
    D2ItemDataTbl* bases = nullptr;
    sgptDataTable* records = nullptr;
    if (!RewardTables(bases, records))
        return Failure("Tome item tables unavailable");
    DWORD itemCode = 0;
    memcpy(&itemCode, "rmt ", sizeof(itemCode));
    int baseId = -1;
    const ItemsTxt* base = D2COMMON_GetItemTextFromItemCode(itemCode, &baseId);
    const int miscOffset = bases->nWeaponsTxtRecordCount +
        bases->nArmorTxtRecordCount;
    if (!Readable(base, sizeof(ItemsTxt)) ||
        baseId < miscOffset || baseId >= bases->nItemsTxtRecordCount ||
        base != bases->pItemsTxt + baseId || base->dwcode != itemCode ||
        !RoguelikeDepthMagic::TomeIdentity(2, base->szCode) ||
        base->binvwidth != 1 || base->binvheight != 2 ||
        !RewardQualityAllowed(bases, records, baseId, 2))
        return Failure("Tome normal charm base unavailable");
    Pending reward;
    reward.id = "starter-tome";
    reward.playerId = player->dwUnitId;
    reward.level = itemLevel;
    reward.quality = 2;
    reward.seed = entropy ? entropy : 1;
    reward.expectedEpoch = runEpoch;
    reward.baseId = baseId;
    reward.uniqueId = reward.setId = -1;
    const GroundItemResult generated = CreateGroundItem(
        game, player, reward, zombie, false, 0, false);
    if (generated.error) {
        json failure = Failure(generated.error);
        if (generated.item)
            failure["cleanup_uncertain"] =
                !RemoveRolledItem(game, player, generated.item);
        return failure;
    }
    UnitAny* item = generated.item;
    const ItemsTxt* text = Readable(item, sizeof(UnitAny)) ?
        D2COMMON_GetItemText(item->dwTxtFileNo) : nullptr;
    if (!Readable(item, sizeof(UnitAny)) ||
        !Readable(item->pItemData, sizeof(ItemData)) ||
        !Readable(text, sizeof(ItemsTxt)) ||
        item->dwMode != ITEM_MODE_ON_GROUND ||
        !RoguelikeDepthMagic::TomeIdentity(
            item->pItemData->dwQuality, text->szCode) ||
        item->dwTxtFileNo != static_cast<DWORD>(baseId) ||
        item->pItemData->dwItemLevel != static_cast<DWORD>(itemLevel) ||
        std::any_of(std::begin(RoguelikeDepthMagic::kTomeBankIds),
            std::end(RoguelikeDepthMagic::kTomeBankIds), [item](unsigned stat) {
                return D2COMMON_GetUnitStat(item, stat, 0) != 0;
            })) {
        json failure = Failure("Tome constructor changed base, identity, ground mode or marker state");
        failure["cleanup_uncertain"] = !Readable(item, sizeof(UnitAny)) ||
            !Readable(item->pItemData, sizeof(ItemData)) ||
            !RemoveRolledItem(game, player, item);
        return failure;
    }
    return {{"ok", true}, {"item_id", item->dwUnitId}};
}
bool ResolveBossUnique(const sgptDataTable& records, const char* name,
    DWORD code, Pending& reward) {
    if (!records.dwUniqItemsRecs || records.dwUniqItemsRecs > 32768 ||
        !Readable(records.pUniqueItemsTxt,
            records.dwUniqItemsRecs * sizeof(UniqueItemsTxt))) return false;
    for (DWORD index = 0; index < records.dwUniqItemsRecs; ++index) {
        const auto& row = records.pUniqueItemsTxt[index];
        if (std::string_view(row.szName, strnlen_s(row.szName, sizeof(row.szName))) != name)
            continue;
        if (reward.uniqueId >= 0 || memcmp(row.szCode, &code, 3) ||
            (row.szCode[3] != ' ' && row.szCode[3] != '\0') ||
            !(row.dwUniqueItemFlags & 1) || !row.wLvl) return false;
        reward.uniqueId = static_cast<int>(index);
        reward.level = (std::max)(reward.level, static_cast<int>(row.wLvl));
    }
    reward.quality = 7;
    return reward.uniqueId >= 0;
}
json DropRunExact(void* game, UnitAny* player, UnitAny* dropper,
    int itemLevel, DWORD entropy, const char* code,
    const char* uniqueName, bool miscOnly, UnitAny** itemOut = nullptr,
    int quality = 2, bool identify = false, int goldAmount = 0) {
    D2ItemDataTbl* bases = nullptr;
    sgptDataTable* records = nullptr;
    if (!RewardTables(bases, records))
        return Failure("run misc item tables unavailable");
    DWORD itemCode = 0;
    memcpy(&itemCode, code, sizeof(itemCode));
    int baseId = -1;
    const ItemsTxt* base = D2COMMON_GetItemTextFromItemCode(itemCode, &baseId);
    const int miscOffset = bases->nWeaponsTxtRecordCount +
        bases->nArmorTxtRecordCount;
    if (!Readable(base, sizeof(ItemsTxt)) ||
        baseId < (miscOnly ? miscOffset : 0) || baseId >= bases->nItemsTxtRecordCount ||
        base != bases->pItemsTxt + baseId || base->dwcode != itemCode)
        return Failure("exact reward base unavailable");
    Pending reward;
    reward.id = "run-exact";
    reward.playerId = player->dwUnitId;
    reward.level = itemLevel;
    reward.quality = quality;
    reward.seed = entropy ? entropy : 1;
    reward.expectedEpoch = runEpoch;
    reward.baseId = baseId;
    reward.uniqueId = reward.setId = -1;
    if (uniqueName && !ResolveBossUnique(*records, uniqueName, itemCode, reward))
        return Failure("native boss unique item record unavailable");
    if (!miscOnly && (reward.uniqueId < 0 ||
        records->pUniqueItemsTxt[reward.uniqueId].wLvl != RoguelikeBosses::kExclusiveLevel ||
        records->pUniqueItemsTxt[reward.uniqueId].dwRarity != 0))
        return Failure("expected a pinnacle-exclusive unique record");
    const GroundItemResult generated = CreateGroundItem(
        game, player, reward, dropper, false, 0, identify, goldAmount);
    if (generated.error) {
        json failure = Failure(generated.error);
        if (generated.item)
            failure["cleanup_uncertain"] =
                !RemoveRolledItem(game, player, generated.item);
        return failure;
    }
    UnitAny* item = generated.item;
    const ItemsTxt* created = Readable(item, sizeof(UnitAny)) ?
        D2COMMON_GetItemText(item->dwTxtFileNo) : nullptr;
    if (!Readable(item, sizeof(UnitAny)) ||
        !Readable(item->pItemData, sizeof(ItemData)) ||
        !Readable(created, sizeof(ItemsTxt)) ||
        item->dwMode != ITEM_MODE_ON_GROUND ||
        item->dwTxtFileNo != static_cast<DWORD>(baseId) ||
        created->dwcode != itemCode ||
        item->pItemData->dwQuality != static_cast<DWORD>(reward.quality) ||
        (goldAmount != 0 && D2COMMON_GetUnitStat(item, STAT_GOLD, 0) != goldAmount) ||
        (uniqueName ?
            item->pItemData->dwFileIndex != static_cast<DWORD>(reward.uniqueId) :
            item->pItemData->dwItemLevel != static_cast<DWORD>(itemLevel))) {
        json failure = Failure("constructor changed exact reward or ground mode");
        failure["cleanup_uncertain"] = !Readable(item, sizeof(UnitAny)) ||
            !Readable(item->pItemData, sizeof(ItemData)) ||
            !RemoveRolledItem(game, player, item);
        return failure;
    }
    if (itemOut) *itemOut = item;
    return {{"ok", true}, {"item_id", item->dwUnitId}};
}
json DropRunMisc(void* game, UnitAny* player, UnitAny* dropper,
    int itemLevel, DWORD entropy, const char* code,
    const char* uniqueName = nullptr, UnitAny** itemOut = nullptr,
    int quality = 2, bool identify = false, int goldAmount = 0) {
    return DropRunExact(game, player, dropper, itemLevel, entropy, code,
        uniqueName, true, itemOut, quality, identify, goldAmount);
}
// PD2 requests these at level 131; the constructor returns normal misc bases.
bool RollChaseMaterial(std::minstd_rand& random, unsigned oneIn, int absoluteDepth) {
    const unsigned tickets = oneIn * RoguelikeLoot::kBasisPoints;
    return std::uniform_int_distribution<unsigned>(1, tickets)(random) <=
        RoguelikeLoot::DepthReward(RoguelikeLoot::kBasisPoints, absoluteDepth, tickets);
}
void DropChaseMaterial(void* game, UnitAny* player, UnitAny* monster,
    const char* code, DWORD seed) {
    const json item = DropRunMisc(game, player, monster, 131, seed, code);
    if (!item.value("ok", false)) ReportRunDropFailure(game, player, item);
}
json DropForgeToken(void* game, UnitAny* player, unsigned effect,
    int itemLevel, DWORD entropy) {
    if (effect >= RoguelikeProgression::forgeEffectCount)
        return Failure("Forge token effect is outside the registry");
    const char* code = RoguelikeProgression::ForgeToken(
        static_cast<RoguelikeProgression::ForgeEffect>(effect));
    if (!code) return Failure("Forge token code is not registered");
    const char packedCode[4] = {code[0], code[1], code[2], ' '};
    DWORD itemCode = 0;
    memcpy(&itemCode, packedCode, sizeof(itemCode));
    D2ItemDataTbl* bases = nullptr;
    sgptDataTable* records = nullptr;
    if (!RewardTables(bases, records))
        return Failure("Forge token item tables unavailable");
    int baseId = -1;
    const ItemsTxt* base = D2COMMON_GetItemTextFromItemCode(itemCode, &baseId);
    const int miscOffset = bases->nWeaponsTxtRecordCount +
        bases->nArmorTxtRecordCount;
    if (!Readable(base, sizeof(ItemsTxt)) || baseId < miscOffset ||
        baseId >= bases->nItemsTxtRecordCount ||
        base != bases->pItemsTxt + baseId || base->dwcode != itemCode)
        return Failure("Forge token lookup did not resolve the expected misc row");
    if (memcmp(base->szCode, packedCode, 3) ||
        (base->szCode[3] != ' ' && base->szCode[3] != '\0'))
        return Failure("Forge token row code differs from requested three-byte code");
    if (base->bspawnable)
        return Failure("Forge token base is spawnable");
    if (!RewardQualityAllowed(bases, records, baseId, 2))
        return Failure("Forge token base does not allow normal quality");
    json dropped = DropRunMisc(game, player, nullptr, itemLevel, entropy,
        packedCode);
    if (!dropped.value("ok", false) || !dropped.contains("item_id"))
        return dropped;
    const DWORD id = dropped["item_id"].get<DWORD>();
    UnitAny* item = FindRolledItem(game, id);
    const ItemsTxt* actual = item && Readable(item, sizeof(UnitAny)) ?
        D2COMMON_GetItemText(item->dwTxtFileNo) : nullptr;
    if (!item || !Readable(item->pItemData, sizeof(ItemData)) ||
        !Readable(actual, sizeof(ItemsTxt)) ||
        item->dwMode != ITEM_MODE_ON_GROUND ||
        item->dwTxtFileNo != static_cast<DWORD>(baseId) ||
        actual->dwcode != itemCode || item->pItemData->dwQuality != 2) {
        json failure = Failure("Forge token constructor changed base or ground state");
        failure["cleanup_uncertain"] = !item || !RemoveRolledItem(game, player, item);
        return failure;
    }
    dropped["effect"] = effect;
    dropped["code"] = std::string(code, 3);
    return dropped;
}
bool PrepareUniqueRewardStack(UnitAny* item) {
    const ItemsTxt* base = D2COMMON_GetItemText(item->dwTxtFileNo);
    if (!Readable(base, sizeof(*base))) return false;
    if (!base->bstackable) return true;
    // Keep a valid native roll. For an empty stack use this base's own
    // spawn quantity before the WSS selector reads the item.
    const DWORD quantity = D2COMMON_GetUnitStat(item, STAT_AMMOQUANTITY, 0);
    if (quantity && quantity >= base->dwminstack && quantity <= base->dwmaxstack)
        return true;
    const DWORD spawn = base->dwspawnstack;
    if (!setNativeItemStat || !spawn || spawn < base->dwminstack ||
        spawn > base->dwmaxstack || spawn > INT_MAX) return false;
    setNativeItemStat(item, STAT_AMMOQUANTITY, static_cast<int>(spawn), 0);
    return D2COMMON_GetUnitStat(item, STAT_AMMOQUANTITY, 0) == spawn;
}
json DropRunReward(void* game, UnitAny* player, int itemLevel, int playerLevel,
    int quality, bool starter, DWORD entropy, bool socketed = false,
    UnitAny* dropper = nullptr,
    RoguelikeLoot::BaseKind baseKind = RoguelikeLoot::BaseKind::Equipment,
    int charmSize = 0, bool corrupt = false,
    const int* excludedUniqueIds = nullptr,
    unsigned excludedUniqueCount = 0, bool includeDiagnostics = false,
    bool dedicatedReward = false, std::minstd_rand* combatRandom = nullptr) {
    constexpr int kMinimumRewardSockets = 2;
    Pending reward;
    int maximumSockets = 0;
    reward.id = "run-reward";
    reward.playerId = player->dwUnitId;
    reward.level = itemLevel;
    reward.quality = quality;
    reward.baseId = reward.uniqueId = reward.setId = -1;
    reward.seed = entropy ? entropy : 1;
    reward.expectedEpoch = runEpoch;
    using RoguelikeLoot::NamedRewardSource;
    // Only premium boss slots request corrupted drops from a monster.
    // The corruption diagnostic and Treasure rolls have no monster anchor.
    const auto source = dedicatedReward ? NamedRewardSource::Dedicated :
        corrupt && dropper ? NamedRewardSource::PremiumBoss : NamedRewardSource::Other;
    if (!SelectReward(reward, itemLevel, playerLevel, starter, entropy,
            socketed ? kMinimumRewardSockets : 0,
            baseKind, charmSize, &maximumSockets,
            excludedUniqueIds, excludedUniqueCount, source))
        return Failure("no compiled level-eligible reward base and quality");
    if (!RetainCombatItem(combatRandom))
        return {{"ok", true}, {"omitted", true}};
    WssCorruptionSelection corruption{};
    std::string corruptionError;
    if (socketed && !setNativeItemStat)
        return Failure("native socket stat setter unavailable");
    const GroundItemResult generated = CreateGroundItem(
        game, player, reward, dropper, socketed, reward.seed, false);
    if (generated.error) {
        json failure = Failure(generated.error);
        if (generated.item)
            failure["cleanup_uncertain"] =
                !RemoveRolledItem(game, player, generated.item);
        return failure;
    }
    UnitAny* item = generated.item;
    if (socketed) {
        // Force the native socketed item structure during construction; the
        // engine's seed is not a reliable selector for its actual socket count.
        std::minstd_rand socketRandom(reward.seed);
        const DWORD count = RoguelikeLoot::RewardSocketCount(itemLevel, maximumSockets, socketRandom());
        if (D2COMMON_GetUnitStat(item, STAT_SOCKETS, 0) != count)
            setNativeItemStat(item, STAT_SOCKETS, count, 0);
        if (!(item->pItemData->dwFlags & ITEM_HASSOCKETS) ||
            D2COMMON_GetUnitStat(item, STAT_SOCKETS, 0) != count) {
            json failure = Failure("native socket reward did not retain the rolled count");
            failure["cleanup_uncertain"] = !RemoveRolledItem(game, player, item);
            return failure;
        }
    }
    if ((dedicatedReward || (source == NamedRewardSource::PremiumBoss && quality == 7)) &&
        (item->dwMode != ITEM_MODE_ON_GROUND ||
         item->dwTxtFileNo != static_cast<DWORD>(reward.baseId) ||
         item->pItemData->dwItemLevel != static_cast<DWORD>(itemLevel) ||
         item->pItemData->dwQuality != static_cast<DWORD>(quality) ||
         item->pItemData->dwFileIndex != static_cast<DWORD>(
             quality == 7 ? reward.uniqueId : reward.setId) ||
         (quality == 7 && !PrepareUniqueRewardStack(item)))) {
        json failure = Failure("named reward constructor changed level, quality, identity or stack");
        failure["cleanup_uncertain"] = !RemoveRolledItem(game, player, item);
        return failure;
    }
    const DWORD actualQuality = item->pItemData->dwQuality;
    if (corrupt && ((actualQuality != 6 && actualQuality != 7) ||
        !ApplyWssCorruption(game, item, entropy, corruption, corruptionError) ||
        D2COMMON_GetUnitStat(item, STAT_CORRUPTED, 0) != corruption.output.marker ||
        D2COMMON_GetUnitStat(item, STAT_CORRUPTOR, 0) != corruption.output.corruptor)) {
        json failure = Failure(corruptionError.empty() ?
            "native reward did not retain a corrupted rare or unique" : corruptionError);
        failure["cleanup_uncertain"] = !RemoveRolledItem(game, player, item);
        return failure;
    }
    json result = {{"ok", true}, {"item_id", item->dwUnitId}, {"quality", actualQuality}};
    if (corrupt) {
        result["corruption_marker"] = corruption.output.marker;
        result["corruptor"] = corruption.output.corruptor;
    }
    // Count only successful ground drops, never eligibility probes or omitted rolls.
    if (actualQuality == 5 && item->pItemData->dwFileIndex < runSetPieces.size())
        runSetPieces.set(item->pItemData->dwFileIndex);
    if (actualQuality == 7) result["unique_id"] = item->pItemData->dwFileIndex;
    if (includeDiagnostics) {
        result["item_level"] = item->pItemData->dwItemLevel;
        result["corrupted"] = corrupt;
        if (corrupt) result["corruption"] = WssCorruptionJson(corruption);
    }
    return result;
}
void ReportCorruptionTest(void* game, UnitAny* player) {
    if (!game || !player || player->dwType != UNIT_PLAYER) return;
    const int playerLevel = MarketCharacterLevel();
    json result = playerLevel >= 1 && playerLevel <= 99 ?
        DropRunReward(game, player, playerLevel, playerLevel, 7, false,
            GetTickCount() ^ player->dwUnitId ^ (playerLevel * 2654435761u),
            false, nullptr, RoguelikeLoot::BaseKind::Equipment, 0, true, nullptr, 0, true) :
        Failure("corruption test has no valid character level");
    std::string text;
    if (!result.value("ok", false)) {
        text = "Corrupt-drop test failed: " +
            result.value("error", std::string("reward generation failed"));
    } else {
        const json& corruption = result["corruption"];
        text = "Corrupt drop created: item " +
            std::to_string(result.value("item_id", 0u)) +
            ", unique " + std::to_string(result.value("unique_id", -1)) +
            ", ilvl " + std::to_string(result.value("item_level", 0)) +
            ", recipe row " + std::to_string(
                corruption.value("recipe_row", 0u)) +
            ", roll " + std::to_string(corruption.value("roll", 0)) +
            ", marker " + std::to_string(
                corruption.value("marker", 0));
    }
    if (text.size() > 120) text.resize(120);
    BYTE message[128] = {0x15, 1, 0};
    memcpy(message + 3, text.data(), text.size());
    originalChat(game, player, message, static_cast<int>(text.size() + 4));
}
int GemTier(const char* code) {
    if (code[0] != 'g') return -1;
    switch (code[1]) {
    case 's': return 2;
    case 'l': return 3;
    case 'p': return 4;
    default: return -1;
    }
}
int GemColor(const char* code) {
    const char* colors = "vybgrw";
    for (int i = 0; i < 6; ++i)
        if (code[2] == colors[i]) return i;
    return -1;
}
int RuneTier(const char* code) {
    if (code[0] != 'r' || code[1] < '0' || code[1] > '3' ||
        code[2] < '0' || code[2] > '9') return -1;
    const int rank = (code[1] - '0') * 10 + code[2] - '0';
    return rank >= 1 && rank <= 33 ? rank - 1 : -1;
}
int SelectMaterialBase(D2ItemDataTbl* bases, int itemLevel, int playerLevel,
    RunMaterial kind, DWORD entropy, int socketablesDepth) {
    if (!bases || !bases->pItemsTxt || !bases->pArmor || !bases->pMisc ||
        itemLevel < 1 || itemLevel > 99 || playerLevel < 1 || playerLevel > 99 ||
        bases->nMiscTxtRecordCount < 1 || bases->nMiscTxtRecordCount > 32768)
        return -1;
    const int miscOffset =
        bases->nWeaponsTxtRecordCount + bases->nArmorTxtRecordCount;
    if (bases->pMisc != bases->pItemsTxt + miscOffset ||
        bases->nItemsTxtRecordCount < miscOffset + bases->nMiscTxtRecordCount)
        return -1;
    RoguelikeLoot::RuneBases runeBases;
    runeBases.fill(-1);
    std::array<std::array<int, 6>, 5> gemBases{};
    for (auto& tier : gemBases) tier.fill(-1);
    for (int index = 0; index < bases->nMiscTxtRecordCount; ++index) {
        const ItemsTxt& row = bases->pMisc[index];
        // Both material tiers are run-scaled, independently of vanilla base level.
        if (!row.bspawnable || row.bquest ||
            (row.szCode[3] != 0 && row.szCode[3] != ' '))
            continue;
        if (kind == RunMaterial::Rune) {
            const int tier = RuneTier(row.szCode);
            if (tier >= 0 && runeBases[tier] < 0) runeBases[tier] = index;
        } else {
            const int tier = GemTier(row.szCode);
            const int color = GemColor(row.szCode);
            if (tier >= 0 && color >= 0 && gemBases[tier][color] < 0)
                gemBases[tier][color] = index;
        }
    }
    std::minstd_rand random(entropy ? entropy : 1);
    if (kind == RunMaterial::Rune) {
        const auto ceilingRoll = std::uniform_int_distribution<unsigned>(
            0, RoguelikeLoot::kBasisPoints - 1)(random);
        const unsigned tier = socketablesDepth > 0 ?
            RoguelikeLoot::SocketablesRuneTierForRoll(itemLevel, ceilingRoll, random(),
                &runeBases, socketablesDepth) :
            RoguelikeLoot::RuneTierForRoll(itemLevel, ceilingRoll, random(), &runeBases);
        return tier < runeBases.size() ? miscOffset + runeBases[tier] : -1;
    }
    const auto roll = static_cast<unsigned>(random()) % RoguelikeLoot::kBasisPoints;
    const unsigned tier = socketablesDepth > 0 ?
        RoguelikeLoot::SocketablesGemTier(socketablesDepth, roll) :
        RoguelikeLoot::GemRewardTier(itemLevel, roll);
    const unsigned firstColor = static_cast<unsigned>(random()) % 6u;
    for (unsigned offset = 0; offset < 6; ++offset) {
        const unsigned color = (firstColor + offset) % 6u;
        if (gemBases[tier][color] >= 0)
            return miscOffset + gemBases[tier][color];
    }
    return -1;
}
json DropRunMaterial(void* game, UnitAny* player, int itemLevel, int playerLevel,
    RunMaterial kind, DWORD entropy, UnitAny* dropper = nullptr,
    std::minstd_rand* combatRandom = nullptr, int socketablesDepth = 0) {
    D2ItemDataTbl* bases = nullptr;
    sgptDataTable* records = nullptr;
    if (!RewardTables(bases, records))
        return Failure("compiled misc reward rows unavailable");
    const int base = SelectMaterialBase(
        bases, itemLevel, playerLevel, kind, entropy, socketablesDepth);
    if (base < 0) return Failure("no compiled level-eligible gem or rune");
    if (!RetainCombatItem(combatRandom))
        return {{"ok", true}, {"omitted", true}};
    Pending reward;
    reward.id = "run-material";
    reward.playerId = player->dwUnitId;
    reward.level = itemLevel;
    reward.quality = 2;
    reward.seed = entropy ? entropy : 1;
    reward.expectedEpoch = runEpoch;
    reward.baseId = base;
    const GroundItemResult generated = CreateGroundItem(
        game, player, reward, dropper, false, 0, false);
    if (generated.error) {
        json failure = Failure(generated.error);
        if (generated.item)
            failure["cleanup_uncertain"] =
                !RemoveRolledItem(game, player, generated.item);
        return failure;
    }
    return {{"ok", true}, {"item_id", generated.item->dwUnitId}};
}
json DropRunCategory(void* game, UnitAny* player, UnitAny* monster,
    int itemLevel, int playerLevel, RoguelikeLoot::BaseKind kind,
    DWORD entropy, int absoluteDepth, std::minstd_rand* combatRandom = nullptr) {
    const DWORD baseSeed = entropy ^ 0x63d83595u;
    const int quality = RoguelikeLoot::AccessoryQuality(kind, itemLevel,
        EquipmentQualityRoll(entropy ^ 0xa511e9b3u), RunMagicFind(player), absoluteDepth);
    const bool charm = kind == RoguelikeLoot::BaseKind::Charm;
    int charmSize = 0;
    if (charm)
        charmSize = static_cast<int>(
            RoguelikeLoot::CharmSizeForRewardIndex(entropy));
    const auto spawn = [&](int itemQuality, int selectedCharmSize) {
        return DropRunReward(game, player, itemLevel, playerLevel,
            itemQuality, false, baseSeed, 0, monster, kind, selectedCharmSize,
            false, nullptr, 0, false, false, combatRandom);
    };
    const auto noEligibleRewardBase = [](const json& drop) {
        return !drop.value("ok", false) &&
            drop.value("error", "") ==
                "no compiled level-eligible reward base and quality";
    };
    json result = spawn(quality, charmSize);
    if (noEligibleRewardBase(result) && (quality == 5 || quality == 7))
        result = spawn(charm ? 4 : 6, charm ? charmSize : 0);
    return result;
}
json DropRunSocketable(void* game, UnitAny* player, UnitAny* monster,
    int itemLevel, int playerLevel, int runDepth, unsigned materialSlot, DWORD entropy,
    std::minstd_rand* combatRandom = nullptr) {
    switch (materialSlot % 3u) {
    case 0:
        return DropRunMaterial(game, player, itemLevel, playerLevel,
            RunMaterial::Gem, entropy, monster, combatRandom, runDepth);
    case 1:
        return DropRunMaterial(game, player, itemLevel, playerLevel,
            RunMaterial::Rune, entropy, monster, combatRandom, runDepth);
    default:
        return DropRunCategory(game, player, monster, itemLevel, playerLevel,
            RoguelikeLoot::BaseKind::Jewel, entropy, runDepth, combatRandom);
    }
}
json DropMonsterItem(void* game, UnitAny* player, UnitAny* monster,
    int itemLevel, int playerLevel, const ZoneSlot& zone, RoguelikeLoot::DropKind kind,
    DWORD entropy, unsigned materialSlot, std::minstd_rand* combatRandom,
    unsigned rewardBonusBP) {
    using namespace RoguelikeLoot;
    switch (kind) {
    case DropKind::Equipment:
    case DropKind::SocketedEquipment: {
        const bool sockets = kind == DropKind::SocketedEquipment;
        const bool starter = !sockets && zone.absoluteDepth == 1;
        const int quality = sockets ? 2 : RunEquipmentQuality(
            zone, entropy ^ 0x85ebca6bu, starter, rewardBonusBP);
        return DropRunReward(game, player, itemLevel, playerLevel, quality, starter,
            entropy, sockets, monster, BaseKind::Equipment, 0, false, nullptr, 0,
            false, false, combatRandom);
    }
    case DropKind::Socketable:
        return DropRunSocketable(game, player, monster, itemLevel, playerLevel,
            zone.absoluteDepth, materialSlot, entropy, combatRandom);
    case DropKind::Jewelry:
    case DropKind::Charms:
        return DropRunCategory(game, player, monster, itemLevel, playerLevel,
            kind == DropKind::Jewelry ? BaseKind::Jewelry : BaseKind::Charm, entropy,
            zone.absoluteDepth);
    case DropKind::Unique:
    case DropKind::Set:
        return DropRunReward(game, player, itemLevel, playerLevel,
            kind == DropKind::Unique ? 7 : 5, false, entropy, false, monster,
            BaseKind::Equipment, 0, false, nullptr, 0, false, true);
    case DropKind::None:
        break;
    }
    return Failure("invalid monster-drop plan");
}
bool DropMonsterGroup(void* game, UnitAny* player, UnitAny* monster,
    int itemLevel, int playerLevel, const ZoneSlot& zone, RoguelikeLoot::DropGroup group,
    unsigned firstIndex, std::minstd_rand* combatRandom,
    std::minstd_rand& random, unsigned rewardBonusBP) {
    const bool focusedGear = RoguelikeLoot::IsFocusedGearDrop(group.kind);
    for (unsigned index = 0; index < group.count; ++index) {
        if (focusedGear && !RoguelikeLoot::KeepFocusedGearRoll(random(), group.kind,
                combatRandom ? zone.lootScaleBP : 0, zone.absoluteDepth)) continue;
        const unsigned materialSlot = firstIndex + index;
        const DWORD entropy = static_cast<DWORD>(random()) ^
            monster->dwUnitId ^ (materialSlot * 2246822519u);
        const json reward = DropMonsterItem(
            game, player, monster, itemLevel, playerLevel, zone, group.kind,
            entropy, materialSlot, combatRandom, rewardBonusBP);
        if (!reward.value("ok", false)) {
            ReportRunDropFailure(game, player, reward);
            return false;
        }
    }
    return true;
}
bool DropMonsterLoot(void* game, UnitAny* player, UnitAny* monster,
    int itemLevel, int level, bool designatedBoss) {
    const ZoneSlot& zone = zoneSlots[level];
    const unsigned rewardBonusBP = MapRewardBonusBP(level, designatedBoss);
    const int runDepth = zone.absoluteDepth;
    const auto focus = zone.reward;
    const int playerLevel = MarketCharacterLevel();
    if (playerLevel < 1 || playerLevel > 99) {
        ReportRunDropFailure(game, player, Failure("monster loot has no valid character level"));
        return false;
    }
    const DWORD seed = GetTickCount() ^ (monster->dwUnitId * 2654435761u);
    std::minstd_rand random(seed ? seed : 1);
    if (!RollFocusedReward(focus, player, random, rewardBonusBP, runDepth,
            designatedBoss ? 0 : zone.lootScaleBP)) return true;
    if (runDepth >= 1 && runDepth <= 10 && !RoguelikeLoot::SparseFocus(focus)) {
        std::minstd_rand potionRandom((seed ^ 0x85ebca6bu) | 1u);
        const auto roll = std::uniform_int_distribution<unsigned>(
            0, RoguelikeLoot::kBasisPoints - 1)(potionRandom);
        if (RoguelikeLoot::DropsEarlyManaPotion(runDepth, roll)) {
            const json potion = DropRunMisc(game, player, monster, itemLevel,
                static_cast<DWORD>(potionRandom()), "mp1 ");
            if (!potion.value("ok", false)) {
                ReportRunDropFailure(game, player, potion);
                if (!runError.empty()) return false;
            }
        }
    }
    const auto primaryCount = static_cast<std::uint8_t>(
        RoguelikeLoot::MonsterDropCountAtDepth(runDepth,
            static_cast<std::uint32_t>(random()) %
                RoguelikeLoot::kBasisPoints));
    const RoguelikeLoot::MonsterDropPlan plan =
        RoguelikeLoot::PlanMonsterDrops(focus, primaryCount);
    std::minstd_rand* combatRandom = designatedBoss ? nullptr : &random;
    if (!DropMonsterGroup(game, player, monster, itemLevel, playerLevel, zone,
            plan.primary, 0, combatRandom, random, rewardBonusBP) ||
        !DropMonsterGroup(game, player, monster, itemLevel, playerLevel, zone,
            plan.secondary, plan.primary.count, combatRandom, random, rewardBonusBP))
        return false;
    // One extra specialist rune per successful kill roll, outside both gear filters.
    if (focus == Pending::RewardFocus::Socketables && rewardBonusBP &&
        random() % RoguelikeLoot::kBasisPoints <
            RoguelikeLoot::DepthReward(rewardBonusBP, runDepth, RoguelikeLoot::kBasisPoints)) {
        const json rune = DropRunMaterial(game, player, itemLevel, playerLevel,
            RunMaterial::Rune, static_cast<DWORD>(random()) ^ monster->dwUnitId,
            monster, nullptr, runDepth);
        if (!rune.value("ok", false)) {
            ReportRunDropFailure(game, player, rune);
            return false;
        }
    }
    return true;
}
// S14 D2Game RVA A24C0 (the image is byte-identical to S13 Patch #2): EAX=actor,
// stack=(game, room, x, y, destination, source-object-out, object-class,
// permanent), callee RET 20h. Null actor bypasses the town-only Cow/Uber gate at A24FC.
using PortalConstructor = int (__stdcall*)(void*, Room1*, int, int, int, UnitAny**, int, int);
const BYTE* VerifiedPortalEntry(std::string& error) {
    if (!LabProfile::VerifyServer(error)) return nullptr;
    HMODULE server = GetModuleHandleA("D2Game.dll");
    if (!server) { error = "offline server is not loaded"; return nullptr; }
    const BYTE* entry = reinterpret_cast<const BYTE*>(server) + 0xA24C0;
    const BYTE signature[] = {0x83,0xec,0x0c,0x55,0x8b,0x6c,0x24,0x18,
        0x85,0xed,0x56,0x8b,0xf0,0x75,0x1f};
    if (!Readable(entry, sizeof(signature)) || memcmp(entry, signature, sizeof(signature))) {
        error = "unrecognized pinned S14 portal constructor";
        return nullptr;
    }
    if (!LabProfile::VerifyMod(error)) return nullptr;
    return entry;
}
// S13 D2Game RVA E03A0: ECX=game, EDX=unit ID, EAX=unit type.
UnitAny* FindServerObject(void* game, DWORD id, DWORD expectedClass = 60) {
    HMODULE module = GetModuleHandleA("D2Game.dll");
    if (!module || !game) return nullptr;
    const BYTE* entry = reinterpret_cast<const BYTE*>(module) + 0xE03A0;
    UnitAny* found = nullptr;
    __asm {
        mov ecx, game
        mov edx, id
        mov eax, 2
        call entry
        mov found, eax
    }
    return found && Readable(found, sizeof(UnitAny)) && found->dwType == UNIT_OBJECT &&
        found->dwUnitId == id && found->dwTxtFileNo == expectedClass ? found : nullptr;
}
// The same pinned D2Game lookup is used for spawned monsters. A GUID alone
// is not an owner: compare the live unit pointer with the spawn-time identity.
UnitAny* FindServerMonster(void* game, DWORD id) {
    HMODULE module = GetModuleHandleA("D2Game.dll");
    if (!module || !game || !id) return nullptr;
    const BYTE* entry = reinterpret_cast<const BYTE*>(module) + 0xE03A0;
    UnitAny* found = nullptr;
    __asm {
        mov ecx, game
        mov edx, id
        mov eax, 1
        call entry
        mov found, eax
    }
    return found && Readable(found, sizeof(UnitAny)) &&
        found->dwType == UNIT_MONSTER && found->dwUnitId == id ? found : nullptr;
}
// D2Game+DEA88: hireable pet bucket 7, excluding inactive records. Resolve
// the GUID on the server instead of trusting the client's mercenary portrait.
UnitAny* LiveClearMerc(void* game, UnitAny* player) {
    if (!game || !player || !Readable(player->pPlayerData, sizeof(PlayerData))) return nullptr;
    const DWORD* list = player->pPlayerData->pPetList;
    if (!Readable(list, sizeof(DWORD))) return nullptr;
    const auto* buckets = reinterpret_cast<const DWORD*>(*list);
    constexpr unsigned hireable = 7 * 3; // 12 bytes per pet type
    if (!Readable(buckets, (hireable + 1) * sizeof(DWORD))) return nullptr;
    auto* pet = reinterpret_cast<const DWORD*>(buckets[hireable]);
    for (unsigned i = 0; i < 32 && Readable(pet, 6 * sizeof(DWORD)); ++i) {
        if (!(pet[0] & 1)) {
            UnitAny* merc = FindServerMonster(game, pet[1]);
            if (!merc || merc->dwMode == 0 || merc->dwMode == 12 ||
                static_cast<int>(D2COMMON_GetUnitStat(merc, STAT_HP, 0)) <= 0) return nullptr;
            return merc;
        }
        pet = reinterpret_cast<const DWORD*>(pet[5]);
    }
    return nullptr;
}
json InspectLiveMerc(void* game, UnitAny* player) {
    UnitAny* merc = LiveClearMerc(game, player);
    if (!merc) return nullptr;
    return {{"unit_id", merc->dwUnitId}, {"class_id", merc->dwTxtFileNo},
        {"level", D2COMMON_GetBaseStatSigned(merc, STAT_LEVEL, 0)},
        {"experience", D2COMMON_GetBaseStatSigned(merc, STAT_EXP, 0)},
        {"next_experience", D2COMMON_GetBaseStatSigned(merc, STAT_NEXTEXPERIENCE, 0)}};
}
bool AwardMercClearLevel(void* game, UnitAny* player) {
    UnitAny* merc = LiveClearMerc(game, player);
    if (!merc) return true;
    const int level = D2COMMON_GetBaseStatSigned(merc, STAT_LEVEL, 0);
    if (level < 1) return false;
    if (level >= 99 || level >= static_cast<int>(D2COMMON_GetUnitStat(player, STAT_LEVEL, 0)))
        return true;
    const auto* image = reinterpret_cast<const BYTE*>(GetModuleHandleA("D2Game.dll"));
    if (!image) return false;
    const int next = D2COMMON_GetBaseStatSigned(merc, STAT_NEXTEXPERIENCE, 0);
    // PD2 stops setting the next XP threshold at 98. Its hireling stat
    // refresh still supports 99 and raises XP to that level's saved floor.
    if (level == 98 && !next) {
        const BYTE* grow = image + 0x48BA0;
        const BYTE* notify = image + 0x48950;
        static const BYTE growth[] = {0x83,0xec,0x50,0x55,0x8b,0x6c,0x24,0x60};
        static const BYTE update[] = {0x56,0x50,0x8b,0xf1,0xe8,0x67,0x1b,0xfc,0xff};
        if (!Readable(grow, sizeof(growth)) || memcmp(grow, growth, sizeof(growth)) ||
            !Readable(notify, sizeof(update)) || memcmp(notify, update, sizeof(update))) return false;
        __asm {
            push 99
            push merc
            push player
            push game
            call grow
            mov eax, player
            mov ecx, game
            call notify
        }
        return D2COMMON_GetBaseStatSigned(merc, STAT_LEVEL, 0) == 99;
    }
    // D2Common #10448: threshold(n) = n*n*(n+1)*Exp/Lvl. The coefficient
    // is constant across each hireling's tiers. Keep partial progress by
    // awarding the current level's interval; the next interval is larger.
    const int xp = D2COMMON_GetBaseStatSigned(merc, STAT_EXP, 0);
    const int scale = (level + 1) * (level + 1) * (level + 2);
    if (next <= 0 || next % scale != 0) return false;
    const int floorXp = level * level * (level + 1) * (next / scale);
    if (xp < floorXp || xp >= next) return false;
    const int interval = next - floorXp;
    // D2Game+DEB35 passes half XP in EAX. Use the game's award routine
    // so stat growth, skill refresh, packets and level events stay native.
    const BYTE* entry = image + 0xDDCB0;
    static const BYTE prologue[] = {0x51,0x55,0x8b,0x6c,0x24,0x14,0x57,0x8b,0xf8,0x85,0xff};
    static const BYTE addXp[] = {0x8b,0xd8,0x8d,0x3c,0x7b,0x6a,0x00};
    static const BYTE refresh[] = {0xe8,0xec,0xad,0xf6,0xff,0x8b,0xc6,0x8b,0xcf,0xe8,0x93,0xab,0xf6,0xff};
    if (!Readable(entry, 0xDDDDD - 0xDDCB0) || memcmp(entry, prologue, sizeof(prologue)) ||
        memcmp(image + 0xDDD22, addXp, sizeof(addXp)) ||
        memcmp(image + 0xDDDAF, refresh, sizeof(refresh))) return false;
    const int bonus = interval / 2;
    __asm {
        push level
        push merc
        push player
        push game
        mov eax, bonus
        call entry
    }
    return D2COMMON_GetBaseStatSigned(merc, STAT_LEVEL, 0) == level + 1 &&
        D2COMMON_GetBaseStatSigned(merc, STAT_EXP, 0) == xp + interval;
}
// D2Common S13 GetLevel caches one Level per numeric ID in ActMisc+0x47C.
// An allocated Level stub is still fresh until its Room2 list is generated.
struct TargetStatus {
    bool sourceFound = false;
    bool targetFound = false;
    bool generated = false;
    bool listVerified = false;
    Level* target = nullptr;
};
using RoguelikeProgression::IsRunArenaLevel;
using RoguelikeProgression::UberArena;
bool ArenaBaseline(const LevelsTxt& row, int level, DWORD monsterCount);
bool TargetUnused(UnitAny* player, int target, TargetStatus* status = nullptr) {
    sgptDataTable* table = Tables();
    if ((target != 20 && !IsRunArenaLevel(target)) ||
        !table || !table->pLevelsTxt || !table->pLvlDefs || table->dwLevelsRecs <= target ||
        !Readable(table->pLevelsTxt + target, sizeof(LevelsTxt)) ||
        !Readable(table->pLvlDefs + size_t(target) * 0x9C, 0x9C)) return false;
    const LevelsTxt& row = table->pLevelsTxt[target];
    if (target == 20 ? row.wLevelNo != 20 :
        (!table->pMonStatsTxt || !table->dwMonStatsRecs ||
         (!ArenaBaseline(row, target, table->dwMonStatsRecs) &&
          !(zoneGame && zoneRows == table->pLevelsTxt && zoneSlots[target].configured &&
            !memcmp(&row, &zoneSlots[target].configuredRow, sizeof(row))))))
        return false;
    if (!player || !Readable(player, sizeof(UnitAny)) || !player->pPath ||
        !Readable(player->pPath, sizeof(Path)) || !player->pPath->pRoom1 ||
        !Readable(player->pPath->pRoom1, sizeof(Room1))) return false;
    Room2* room = player->pPath->pRoom1->pRoom2;
    if (!Readable(room, sizeof(Room2)) || !Readable(room->pLevel, sizeof(Level)))
        return false;
    Level* source = room->pLevel;
    ActMisc* misc = source->pMisc;
    if (!Readable(misc, sizeof(ActMisc))) return false;
    Level* level = misc->pLevelFirst;
    bool foundSource = false;
    bool foundTarget = false;
    bool generated = false;
    unsigned count = 0;
    for (; level && count < 512; level = level->pNextLevel, ++count) {
        if (!Readable(level, sizeof(Level)) || level->pMisc != misc) return false;
        if (level == source) foundSource = true;
        if (level->dwLevelNo == target) {
            if (foundTarget) return false;
            foundTarget = true;
            if (status) status->target = level;
            generated = level->pRoom2First != nullptr;
        }
    }
    if (status) {
        status->sourceFound = foundSource;
        status->targetFound = foundTarget;
        status->generated = generated;
        status->listVerified = !level;
    }
    return !level && foundSource && !generated;
}
bool ReusableArena(int level) {
    return IsRunArenaLevel(level) && zoneSlots[level].reusable &&
        !runRetiredDestinations[level] && zoneGame == runGame.load(std::memory_order_acquire) &&
        zoneEpoch == runEpoch && level != runStage.load(std::memory_order_acquire);
}
bool TargetAvailable(UnitAny* player, int target, TargetStatus* status = nullptr) {
    TargetStatus local;
    if (!status) status = &local;
    const bool unused = TargetUnused(player, target, status);
    if (!status->listVerified || !status->sourceFound || runRetiredDestinations[target])
        return false;
    return runUsedAreas[target] ? ReusableArena(target) : unused;
}
json TargetFailure(UnitAny* player, int target, const std::string& id) {
    TargetStatus status;
    TargetUnused(player, target, &status);
    json candidates = json::array();
    for (int cave = 13; cave <= 254; ++cave) {
        if (cave == 17) cave = 138;
        TargetStatus current;
        const bool unused = TargetUnused(player, cave, &current);
        candidates.push_back({{"level", cave}, {"unused", unused},
            {"present", current.targetFound}, {"generated", current.generated},
            {"list_verified", current.listVerified}});
    }
    const int source = player && Readable(player, sizeof(UnitAny)) && player->pPath &&
        Readable(player->pPath, sizeof(Path)) && player->pPath->pRoom1 &&
        Readable(player->pPath->pRoom1, sizeof(Room1)) && player->pPath->pRoom1->pRoom2 &&
        Readable(player->pPath->pRoom1->pRoom2, sizeof(Room2)) &&
        Readable(player->pPath->pRoom1->pRoom2->pLevel, sizeof(Level)) ?
        player->pPath->pRoom1->pRoom2->pLevel->dwLevelNo : 0;
    sgptDataTable* table = Tables();
    json compiled = {{"levels_count", table ? json(table->dwLevelsRecs) : json(nullptr)},
        {"row", nullptr}, {"level_def_readable", false}};
    if (table && target >= 0 && table->dwLevelsRecs > static_cast<DWORD>(target)) {
        if (table->pLevelsTxt && Readable(table->pLevelsTxt + target, sizeof(LevelsTxt))) {
            const LevelsTxt& row = table->pLevelsTxt[target];
            compiled["row"] = {{"id", row.wLevelNo}, {"act", row.nAct},
                {"normal_level", row.wMonLvl[0]}, {"expansion_level", row.wMonLvlEx[0]},
                {"density", row.dwMonDen[0]}, {"num_mon", row.dwNumMon}};
        }
        compiled["level_def_readable"] = table->pLvlDefs &&
            Readable(table->pLvlDefs + size_t(target) * 0x9C, 0x9C);
    }
    return {{"ok", false}, {"code", "destination_not_proven_unused"},
        {"request_id", id}, {"source_level", source}, {"target_level", target},
        {"source_found", status.sourceFound}, {"target_found", status.targetFound},
        {"target_generated", status.generated}, {"list_verified", status.listVerified},
        {"compiled_target", std::move(compiled)}, {"candidates", std::move(candidates)}};
}
// Expose the same authenticated candidates used by the market's native menu.
json InspectMarketHireNames(void* game, int source) {
    if (source >= 255 || zoneGame != game || !zoneSlots[source].configured ||
        zoneSlots[source].kind != Pending::ZoneKind::Merchant ||
        runGame.load(std::memory_order_acquire) != game)
        return nullptr;
    MarketHireRoster roster{};
    if (!BuildMarketRecruitRoster(roster))
        return {{"ok", false}, {"reason", "cross-act recruit data unavailable"}};
    json names = json::array(), recruits = json::array();
    for (const auto& entry : roster) {
        names.push_back(entry.recruit.name);
        recruits.push_back({{"name", entry.recruit.name}, {"act", entry.act + 1},
            {"class_id", entry.monsterClass}, {"variant_id", entry.variant},
            {"price", kMarketHirePrice}});
    }
    return {{"ok", true}, {"names", std::move(names)}, {"recruits", std::move(recruits)}};
}

std::string ArenaRegionMismatchDetail(int cave, const BYTE* region,
    DWORD expectedDensity, bool contextCurrent, const ZoneSlot& slot) {
    if (!Readable(region, 0x2C4))
        return "server arena MonsterRegion unreadable (area " +
            std::to_string(cave) + ")";
    const DWORD observedLevel =
        *reinterpret_cast<const DWORD*>(region + 0x2C0);
    const DWORD observedDensity =
        *reinterpret_cast<const DWORD*>(region + 0x2B8);
    return "server arena MonsterRegion level or density mismatch (area " +
        std::to_string(cave) + ", level " + std::to_string(observedLevel) +
        "/" + std::to_string(cave) + ", density " +
        std::to_string(observedDensity) + "/" +
        std::to_string(expectedDensity) + ", configured " +
        std::to_string(slot.configured) + ", context current " +
        std::to_string(contextCurrent) + ", stored density " +
        std::to_string(slot.regionDensity) + ", row density " +
        std::to_string(slot.configuredRow.dwMonDen[0]) + ")";
}

std::uint64_t AuthoredMapTiles(const sgptDataTable& table, int target);

json SummitLeaseSnapshot(const ZoneSlot& zone) {
    json leases = json::array();
    for (unsigned index = 0; index < zone.summitLeaseDiagnosticCount; ++index) {
        const auto& diagnostic = zone.summitLeaseDiagnostics[index];
        json row = {{"level", diagnostic.level}, {"tile_x", diagnostic.x},
            {"tile_y", diagnostic.y},
            {"acquire_refcount_before", diagnostic.acquireBefore},
            {"acquire_refcount_after", diagnostic.acquireAfterKnown ?
                json(diagnostic.acquireAfter) : json(nullptr)},
            {"release_refcount_before", diagnostic.releaseBeforeKnown ?
                json(diagnostic.releaseBefore) : json(nullptr)},
            {"release_refcount_after", diagnostic.releaseAfterKnown ?
                json(diagnostic.releaseAfter) : json(nullptr)},
            {"acquire_confirmed", diagnostic.acquireConfirmed},
            {"uncertain", diagnostic.uncertain},
            {"held", diagnostic.held},
            {"release_attempted", diagnostic.releaseAttempted},
            {"release_confirmed", diagnostic.releaseConfirmed},
            {"current_refcount", nullptr}};
        if (diagnostic.held && Readable(diagnostic.room2, sizeof(Room2)) &&
            Readable(diagnostic.room2->pLevel, sizeof(Level)) &&
            diagnostic.room2->pLevel->dwLevelNo == diagnostic.level &&
            diagnostic.room2->dwPosX == diagnostic.x &&
            diagnostic.room2->dwPosY == diagnostic.y) {
            const WORD* references = reinterpret_cast<const WORD*>(
                reinterpret_cast<const BYTE*>(diagnostic.room2) + 0x0e);
            if (Readable(references, sizeof(*references)))
                row["current_refcount"] = *references;
        }
        leases.push_back(std::move(row));
    }
    return {{"summit_room_lease_count", zone.summitRoomLeaseCount},
        {"summit_room_leases", std::move(leases)}};
}

json InspectLevels(void* game, UnitAny* player, const Pending& request) {
    if (!ObservationTelemetry::MatchesContext(request.expectedEpoch, game, player))
        return {{"ok", false}, {"code", "stale_epoch"}, {"request_id", request.id}};
    if (!player || !Readable(player, sizeof(UnitAny)) || player->dwUnitId != request.playerId ||
        !Readable(player->pPath, sizeof(Path)) ||
        !Readable(player->pPath->pRoom1, sizeof(Room1)) ||
        !Readable(player->pPath->pRoom1->pRoom2, sizeof(Room2)) ||
        !Readable(player->pPath->pRoom1->pRoom2->pLevel, sizeof(Level)))
        return Failure("server area unavailable");
    std::string imageError;
    if (!VerifiedPortalEntry(imageError)) return Failure(imageError);
    const int source = player->pPath->pRoom1->pRoom2->pLevel->dwLevelNo;
    if (source != 1 && source != 20 && !IsRunArenaLevel(source))
        return Failure("not in an arena, tower room, or starting town");
    // Pinned S13 MonsterRegion.cpp RVA CAB30 allocates one region per level ID:
    // game+0xF0[level] points to a 0x2E4-byte region, whose density at 0x2B8
    // is copied from Levels.txt when constructed, before its rooms generate.
    const auto* indexed = reinterpret_cast<void* const*>(
        reinterpret_cast<const BYTE*>(game) + 0xF0);
    if (!Readable(indexed + source, sizeof(void*)))
        return Failure("server monster region index unavailable");
    const auto* region = reinterpret_cast<const BYTE*>(indexed[source]);
    json population = {{"allocated", region != nullptr}};
    if (region) {
        if (!Readable(region, 0x2C4))
            return Failure("server monster region unreadable");
        const DWORD regionLevel = *reinterpret_cast<const DWORD*>(region + 0x2C0);
        if (regionLevel != static_cast<DWORD>(source))
            return Failure("server monster region level differs from player area");
        population["density"] = *reinterpret_cast<const DWORD*>(region + 0x2B8);
        population["selected_counts"] = {region[0x10], region[0x11], region[0x12]};
        population["selection_state"] = *reinterpret_cast<const DWORD*>(region + 0x0C);
    }
    sgptDataTable* table = Tables();
    if (!table || !table->pLevelsTxt || table->dwLevelsRecs <= source ||
        !Readable(table->pLevelsTxt + source, sizeof(LevelsTxt)))
        return Failure("loaded level row unavailable for region comparison");
    const LevelsTxt& authored = table->pLevelsTxt[source];
    if (authored.wLevelNo != source)
        return Failure("loaded level row differs from player area");
    population["row_density"] = authored.dwMonDen[0];
    population["row_monster_counts"] = authored.dwNumMon;
    population["row_normal_monster"] = authored.wMon[0];
    json levels = json::array();
    ServerSpawns::ArenaLayouts layouts{};
    const bool layoutsVerified = ServerSpawns::ReadArenaLayouts(*table, layouts);
    for (int cave = 13; cave <= 254; ++cave) {
        if (cave == 17) cave = 133;
        if (!IsRunArenaLevel(cave)) continue;
        TargetStatus status;
        const bool fresh = TargetUnused(player, cave, &status) && !zoneSlots[cave].configured &&
            !runUsedAreas[cave] && !runRetiredDestinations[cave];
        if (!status.listVerified || !status.sourceFound)
            return Failure("server level linked list or compiled arena row unverified (area " + std::to_string(cave) + ")");
        if (!Readable(indexed + cave, sizeof(void*)))
            return Failure("server arena monster region index unavailable (area " + std::to_string(cave) + ")");
        const auto* candidateRegion = reinterpret_cast<const BYTE*>(indexed[cave]);
        const bool contextCurrent = zoneEpoch == request.expectedEpoch &&
            zoneGame == game;
        const bool rolled = contextCurrent && zoneSlots[cave].configured;
        const DWORD expectedDensity = rolled ? zoneSlots[cave].regionDensity :
            table->pLevelsTxt[cave].dwMonDen[0];
        if (!candidateRegion && (status.targetFound || status.generated))
            return Failure("server arena MonsterRegion absent for allocated area " +
                std::to_string(cave));
        if (candidateRegion &&
            (!Readable(candidateRegion, 0x2C4) ||
             *reinterpret_cast<const DWORD*>(candidateRegion + 0x2C0) !=
                static_cast<DWORD>(cave) ||
             *reinterpret_cast<const DWORD*>(candidateRegion + 0x2B8) != expectedDensity))
            return Failure(ArenaRegionMismatchDetail(cave, candidateRegion,
                expectedDensity, contextCurrent, zoneSlots[cave]));
        json entry = {{"level", cave}, {"allocated", status.targetFound},
            {"room2_generated", status.generated}, {"fresh", fresh && !UberArena(cave)},
            {"uber_arena", UberArena(cave)},
            {"monster_region_allocated", candidateRegion != nullptr}};
        entry["authored_map_tiles"] = layoutsVerified ? layouts.tiles[cave] : AuthoredMapTiles(*table, cave);
        entry["small_encounter_map"] = layoutsVerified && layouts.smallEncounter[cave];
        if (layoutsVerified && layouts.smallEncounter[cave])
            entry["small_layout"] = layouts.smallEncounter[cave]->path.data();
        entry["tiny_encounter_map"] = layoutsVerified && layouts.tinyEncounter[cave];
        if (layoutsVerified && layouts.tinyEncounter[cave])
            entry["tiny_layout"] = layouts.tinyEncounter[cave]->path.data();
        if (layoutsVerified && layouts.fortress[cave]) entry["fortress_map"] = true;
        if (rolled && layoutsVerified && layouts.eventPreset[cave])
            entry["event_map"] = zoneSlots[cave].preset->path.data();
        if (rolled && zoneSlots[cave].kind == Pending::ZoneKind::Merchant)
            entry["market_act"] = zoneSlots[cave].townAct;
        entry["consumed"] = rolled;
        entry["reusable"] = ReusableArena(cave);
        entry["recycle_error"] = zoneSlots[cave].recycleError;
        entry["deferred_censuses"] = zoneSlots[cave].pendingCensuses;
        entry["magic_find"] = rolled ? json(zoneSlots[cave].magicFind) : json(nullptr);
        entry["run_level"] = rolled && zoneSlots[cave].depth ?
            json(zoneSlots[cave].absoluteDepth) : json(nullptr);
        if (rolled) entry["zone_kind"] = static_cast<int>(zoneSlots[cave].kind);
        json monsterClasses = json::array();
        if (rolled)
            for (unsigned index = 0;
                 index < zoneSlots[cave].selectedMonsterClassCount; ++index)
                monsterClasses.push_back(
                    zoneSlots[cave].selectedMonsterClasses[index]);
        entry["monster_classes"] = std::move(monsterClasses);
        entry["zone_affixes"] = rolled && zoneSlots[cave].depth ?
            ZoneAffixReceipt(zoneSlots[cave].affixes) : json(nullptr);
        json forgeState = nullptr;
        if (rolled && zoneSlots[cave].kind == Pending::ZoneKind::Forge) {
            const ZoneSlot& forge = zoneSlots[cave];
            json offers = json::array();
            for (unsigned index = 0; index < forge.forgeCount && index < 3; ++index) {
                const unsigned effect = forge.forgeEffects[index];
                if (effect >= RoguelikeProgression::forgeEffectCount)
                    return Failure("Forge offer effect is outside the token registry");
                offers.push_back({{"effect", effect},
                    {"token_code", std::string(
                        RoguelikeProgression::ForgeToken(
                            static_cast<RoguelikeProgression::ForgeEffect>(effect)),
                        3)},
                    {"object_id", forge.forgeObjectIds[index]}});
            }
            forgeState = {{"offers", std::move(offers)},
                {"selection", forge.forgeSelection},
                {"token_dropped", forge.forgeTokenDropped},
                {"token_id", forge.forgeTokenId}};
        }
        entry["forge"] = std::move(forgeState);
        if (rolled && zoneSlots[cave].kind == Pending::ZoneKind::Imbue)
            entry["imbue"] = {{"altar_id", zoneSlots[cave].imbueAltarIds[0]},
                {"spent", zoneSlots[cave].imbueSpent}, {"result", zoneSlots[cave].imbueResult}};
        if (rolled && zoneSlots[cave].kind == Pending::ZoneKind::Malus) {
            const auto& zone = zoneSlots[cave];
            entry["malus"] = {{"stand_id", zone.malusIds[0]}, {"guard_id", zone.malusGuardId},
                {"guard_dead", zone.malusGuardDead}, {"claimed", zone.malusClaimed}, {"drops", zone.malusDrops}};
        }
        if (rolled && zoneSlots[cave].kind == Pending::ZoneKind::TreasureFallen) {
            const auto& zone = zoneSlots[cave];
            entry["treasure_fallen"] = {{"fallen_count", zone.fallenCount}, {"half_mask", zone.fallenHalfMask},
                {"killed_mask", zone.fallenKilledMask}, {"fallen_ids", zone.fallenIds},
                {"tower_ids", TreasureTowerIds(cave)}, {"drops", zone.fallenDrops}};
        }
        if (rolled && zoneSlots[cave].kind == Pending::ZoneKind::Armory)
            entry["armory"] = {{"rack_ids", zoneSlots[cave].armoryRackIds},
                {"remaining", zoneSlots[cave].armoryRemaining},
                {"drops", zoneSlots[cave].armoryRackDrops}};
        if (rolled && zoneSlots[cave].kind == Pending::ZoneKind::EvilUrns)
            entry["evil_urns"] = {{"urn_ids", zoneSlots[cave].urnIds},
                {"opened", zoneSlots[cave].urnOpened}};
        if (request.includeSummitLeases && rolled &&
            SummitEvent(zoneSlots[cave].kind)) {
            const json diagnostics = SummitLeaseSnapshot(zoneSlots[cave]);
            entry["summit_room_lease_count"] =
                diagnostics["summit_room_lease_count"];
            entry["summit_room_leases"] =
                diagnostics["summit_room_leases"];
        }
        if (status.targetFound) {
            // S13 D2Common DRLG RVA 2E2C0 reads these two idle-unload gates.
            // They are observations, not proof that adjacent rooms can unload.
            const auto* bytes = reinterpret_cast<const BYTE*>(status.target);
            if (!Readable(bytes, 0x1D8))
                return Failure("server Level idle-unload fields unreadable");
            entry["drlg_room_refs"] = *reinterpret_cast<const DWORD*>(bytes + 0x0C);
            entry["drlg_unload_ticks"] = *reinterpret_cast<const DWORD*>(bytes + 0x1D4);
            unsigned roomCount = 0, directBlockers = 0;
            const Room2* firstBlocker = nullptr;
            for (const Room2* room = status.target->pRoom2First; room; room = room->pRoom2Next) {
                if (++roomCount > 512 || !Readable(room, sizeof(Room2)) ||
                    room->pLevel != status.target)
                    return Failure("server Room2 list unverified");
                if (reinterpret_cast<const BYTE*>(room)[0x44] < 4 ||
                    (room->dwRoomFlags & 0x100000)) {
                    ++directBlockers;
                    if (!firstBlocker) firstBlocker = room;
                }
            }
            entry["drlg_room2_count"] = roomCount;
            entry["drlg_direct_blockers"] = directBlockers;
            entry["drlg_first_blocker"] = firstBlocker
                ? json{{"x", firstBlocker->dwPosX}, {"y", firstBlocker->dwPosY},
                    {"flags", firstBlocker->dwRoomFlags},
                    {"state", reinterpret_cast<const BYTE*>(firstBlocker)[0x44]},
                    {"room1_active", firstBlocker->pRoom1 != nullptr}}
                : json(nullptr);
            json blockerPortals = json::array();
            if (firstBlocker && firstBlocker->pRoom1) {
                const Room1* active = firstBlocker->pRoom1;
                if (!Readable(active, sizeof(Room1)) || active->pRoom2 != firstBlocker)
                    return Failure("server blocking Room1 unverified");
                unsigned units = 0;
                for (UnitAny* unit = active->pUnitFirst; unit; unit = unit->pRoomNext) {
                    if (++units > 2048 || !Readable(unit, sizeof(UnitAny)))
                        return Failure("server blocking room unit chain unverified");
                    if (unit->dwType == UNIT_OBJECT && unit->dwTxtFileNo == 60) {
                        blockerPortals.push_back({{"object_id", unit->dwUnitId},
                            {"owner_type", unit->dwOwnerType}, {"owner_id", unit->dwOwnerId}});
                    }
                }
            }
            entry["drlg_first_blocker_portal"] =
                blockerPortals.size() == 1 ? blockerPortals[0] : json(nullptr);
            entry["drlg_first_blocker_portals"] = std::move(blockerPortals);
        } else {
            entry["drlg_room_refs"] = nullptr;
            entry["drlg_unload_ticks"] = nullptr;
            entry["drlg_room2_count"] = nullptr;
            entry["drlg_direct_blockers"] = nullptr;
            entry["drlg_first_blocker"] = nullptr;
            entry["drlg_first_blocker_portal"] = nullptr;
            entry["drlg_first_blocker_portals"] = nullptr;
        }
        levels.push_back(std::move(entry));
    }
    // Return authoritative identities, not hover strings: same-category
    // rerolls may retain their exact label while changing destination.
    json offeredChoices = json::array();
    {
        std::lock_guard<std::mutex> lock(mutex);
        for (const auto& [id, choice] : ownedJobs) {
            if (!choice->completed || !choice->triggerJob ||
                choice->triggerSource != source ||
                choice->expectedEpoch != request.expectedEpoch ||
                choice->runSerial != runActiveSerial ||
                choice->playerId != player->dwUnitId) continue;
            const auto receipt = portalReceipts.find(id);
            if (receipt == portalReceipts.end() ||
                !receipt->second.second.value("ok", false) ||
                !receipt->second.second.contains("object_id")) continue;
            const json& result = receipt->second.second;
            offeredChoices.push_back({{"object_id", result["object_id"]},
                {"destination_level", result["destination_level"]},
                {"zone_kind", result.value("zone_kind", -1)},
                {"reward_focus", result.value("reward_focus", -1)},
                {"reroll", result.value("reroll", json(nullptr))}});
        }
    }
    const UnitAny* target = player->pPath->pTargetUnit;
    json hireNames = InspectMarketHireNames(game, source);
    if (hireNames.is_object() && hireNames.value("ok", false)) {
        std::lock_guard<std::mutex> lock(mutex);
        observedHireNames.epoch = request.expectedEpoch;
        observedHireNames.playerId = player->dwUnitId;
        observedHireNames.area = source;
        observedHireNames.available.clear();
        for (const auto& name : hireNames["names"])
            observedHireNames.available.push_back(name.get<WORD>());
    }
    const bool auraContext = runAura.game == game &&
        runAura.playerId == player->dwUnitId && runAura.epoch == runEpoch &&
        runAura.config != nullptr;
    const SkillsTxt* auraSkill = auraContext ? RunAuraSkill(runAura.config) : nullptr;
    const DWORD auraFrame = *reinterpret_cast<const DWORD*>(
        reinterpret_cast<const BYTE*>(game) + 0xA8);
    StatList* auraState = auraSkill ?
        D2COMMON_GetStateStatList(player, auraSkill->wAuraState) : nullptr;
    const bool auraStatePresent = auraState != nullptr;
    json shrineExpiry = json::object();
    for (DWORD id = 128; id <= 137; ++id) {
        if (!D2COMMON_GetUnitState(player, id)) continue;
        const StatList* list = D2COMMON_GetStateStatList(player, id);
        if (list && list->_2[0] == id)
            shrineExpiry[std::to_string(id)] = list->_2[1];
    }
    const bool auraActive = auraContext &&
        runAuraPending.load(std::memory_order_acquire) &&
        static_cast<LONG>(auraFrame - runAura.endFrame) < 0;
    return {{"ok", true}, {"status", "observed"}, {"request_id", request.id},
        {"source", "offline_server"}, {"source_level", source},
        {"player_mode", player->dwMode},
        {"player_target_id", target && Readable(target, sizeof(UnitAny)) ?
            json(target->dwUnitId) : json(nullptr)},
        {"levels", std::move(levels)}, {"offered_choices", std::move(offeredChoices)},
        {"population_region", std::move(population)},
        {"market_hire_names", std::move(hireNames)},
        {"run_snapshot_status", ServerSpawns::RunSnapshotStatus()},
        {"native_run", {{"armed", runGame.load(std::memory_order_acquire) == game},
            {"run_serial", runActiveSerial},
            {"test_portal_before_clear", LabProfile::Port() > 0},
            {"skill_shrine_state", D2COMMON_GetUnitState(player, 0x86) != 0},
            {"shrine_expiry_frames", std::move(shrineExpiry)}, {"server_frame", auraFrame},
            {"mercenary", InspectLiveMerc(game, player)},
            {"root_level", runRootLevel},
            {"abyss_entry_voice", abyssEntryVoice.load(std::memory_order_acquire)},
            {"last_portal_sound", lastPortalSound.load()},
            {"stage", runStage.load(std::memory_order_acquire)},
            {"cleared", source < 255 && runCleared[source]},
            {"population_ready", source < 255 && runPopulationReady[source]},
            {"loot_scale_bp", source < 255 ? zoneSlots[source].lootScaleBP : 0},
            {"fortified_pack", source < 255 ? zoneSlots[source].fortifiedPack : json(nullptr)},
            {"encounter", source < 255 ? runEncounters[source] : 0},
            {"invaders", source < 255 ? zoneSlots[source].invaders : json(nullptr)},
            {"encounter_warning", source < 255 && runEncounters[source] == kEncounterDegraded ?
                runEncounterWarning : std::string{}},
            {"clear_reward_item_ids", source < 255 ?
                json(runClearRewardIds[source]) : json(nullptr)},
            {"reward_focus", source < 255 && zoneSlots[source].configured ?
                json(static_cast<int>(zoneSlots[source].reward)) : json(nullptr)},
            {"chest_ids", source < 255 ?
                json(runChestIds[source]) : json(nullptr)},
            {"chest_reward_item_ids", source < 255 ?
                json(runChestRewardIds[source]) : json(nullptr)},
            {"chest_reward_counts", source < 255 ?
                json(runChestRewardCounts[source]) : json(nullptr)},
            {"armed_reroll_item_id", armedReroll.game == game &&
                armedReroll.playerId == player->dwUnitId &&
                armedReroll.epoch == runEpoch && armedReroll.itemId ?
                json(armedReroll.itemId) : json(nullptr)},
            {"run_item_use_packets", runItemUsePackets},
            {"run_item_use_status", runItemUseStatus},
            {"aura_active", auraActive},
            {"aura_state_present", auraStatePresent},
            {"aura_prayer_state_hitpoints_stat", auraState ?
                json(D2COMMON_GetStatValueFromStatList(auraState, 6, 0)) : json(nullptr)},
            {"aura_prayer_state_hpregen_stat", auraState ?
                json(D2COMMON_GetStatValueFromStatList(auraState, 74, 0)) : json(nullptr)},
            {"aura_prayer_effective_hpregen_stat", auraContext ?
                json(D2COMMON_GetUnitStat(player, 74, 0)) : json(nullptr)},
            {"aura_frame", auraContext ? json(auraFrame) : json(nullptr)},
            {"aura_skill_id", auraActive ? json(runAura.config->skillId) : json(nullptr)},
            {"aura_skill_level", auraActive ? json(runAura.config->skillLevel) : json(nullptr)},
            {"aura_expires_frame", auraContext ? json(runAura.endFrame) : json(nullptr)},
            {"aura_last_error", runAura.error},
            {"extra_boss_unit_id", source < 255 && runBossUnit[source] ?
                json(runBossUnit[source]) : json(nullptr)},
            {"boss_formation", source < 255 ? zoneSlots[source].bossFormation.Extras() : 0},
            {"boss_unit_ids", source < 255 ? json(runBossDefeats[source].ids) : json(nullptr)},
            {"boss_defeated_mask", source < 255 ? runBossDefeats[source].defeated : 0u},
            {"boss_rewards_paid", source < 255 && zoneSlots[source].bossRewardsPaid},
            {"boss_rewards", source < 255 ? zoneSlots[source].bossRewards : json(nullptr)},
            {"boss_essence", source < 255 ? zoneSlots[source].bossEssence : json(nullptr)},
            {"market_essence", source < 255 && zoneSlots[source].kind == Pending::ZoneKind::Merchant ?
                json{{"npc_id", zoneSlots[source].essenceOffer.npcId},
                    {"code", zoneSlots[source].essenceOffer.npcId ?
                        json(std::string(RoguelikeEssences::kCodes[zoneSlots[source].essenceOffer.index], 3)) : json(nullptr)},
                    {"price", RoguelikeEssences::kPrice}, {"stocked", zoneSlots[source].essenceOffer.stocked},
                    {"item_id", zoneSlots[source].essenceOffer.itemId}} : json(nullptr)},
            {"natural_drop_failures", runDropFailureCount},
            {"last_natural_drop_error", runDropError},
            {"last_error", runError},
            {"entry_banner_area", drawnEntryBannerArea.load(std::memory_order_acquire)},
            {"akara_permanent_cache_count", observedAkaraPerms},
            {"akara_potion_cache_count", observedAkaraPotions},
            {"akara_trade_matches_record", observedAkaraTrade},
            {"akara_filtered_potions", filteredAkaraPotions},
            {"merchant_equipment_fill", {
                {"attempts", marketEquipmentDiagnostic.attempts},
                {"npc_class", marketEquipmentDiagnostic.npcClass},
                {"player_id", marketEquipmentDiagnostic.playerId},
                {"player_class", marketEquipmentDiagnostic.playerClass},
                {"player_level", marketEquipmentDiagnostic.playerLevel},
                {"status", marketEquipmentDiagnostic.status},
                {"page", marketEquipmentDiagnostic.page},
                {"eligible", marketEquipmentDiagnostic.eligible},
                {"reward_eligible", marketEquipmentDiagnostic.rewardEligible},
                {"matching_class_bases",
                    marketEquipmentDiagnostic.matchingClassBases},
                {"page_type_bases", marketEquipmentDiagnostic.pageTypeBases},
                {"grid_count", marketEquipmentDiagnostic.gridCount},
                {"grid_width", marketEquipmentDiagnostic.gridWidth},
                {"grid_height", marketEquipmentDiagnostic.gridHeight},
                {"grid_cells_present",
                    marketEquipmentDiagnostic.gridCellsPresent},
                {"free_cells", marketEquipmentDiagnostic.freeCells},
                {"placed", marketEquipmentDiagnostic.placed},
                {"total_placed", marketEquipmentDiagnostic.totalPlaced},
                {"unfillable_page", marketEquipmentDiagnostic.unfillablePage},
                {"unfillable_free_cells",
                    marketEquipmentDiagnostic.unfillableFreeCells}}},
            {"last_gold_drop", {{"id", lastGoldRoll.id}, {"rolled", lastGoldRoll.rolled},
                {"paid", lastGoldRoll.paid}}},
            {"natural_equipment_constructor_calls", naturalEquipmentCalls},
            {"natural_equipment_last_quality", naturalEquipmentQuality},
            {"natural_equipment_last_base", naturalEquipmentBase},
            {"natural_equipment_forced", naturalEquipmentForced},
            {"natural_equipment_rejected", naturalEquipmentRejected},
            {"depth_damage_before", hitBefore}, {"depth_damage_after", hitAfter},
            {"boss_damage_hits", runScaledHits},
            {"boss_missile_damage_hits", runScaledMissileHits},
            {"boss_owner_projectile_damage_hits", runBossProjectileHits},
            {"boss_owner_projectile_sample", runBossProjectileOriginal ?
                json{{"boss_id", runBossDamageSources[0].id},
                    {"native_level", runBossDamageSources[0].nativeLevel},
                    {"area_level", source < 255 ? zoneSlots[source].configuredRow.wMonLvl[0] : 0},
                    {"component_offset", runBossProjectileComponent},
                    {"before_raw", runBossProjectileOriginal},
                    {"after_raw", runBossProjectileApplied}} : json(nullptr)},
            {"boss_missile_owner_rejected_hits", runRejectedMissileOwners},
            {"boss_observed_missile_damage", runObservedMissileDamage},
            {"boss_other_attacker_damage", runOtherAttackerDamage},
            {"boss_missile_owner_sample", runMissileDamageSample.id ?
                json{{"id", runMissileDamageSample.id},
                    {"class_id", runMissileDamageSample.classId},
                    {"attacker_type", runMissileDamageSample.type},
                    {"owner_type", runMissileDamageSample.ownerType},
                    {"owner_id", runMissileDamageSample.ownerId}} : json(nullptr)},
            {"boss_damage_sample", runDamageNativeLevel ?
                json{{"native_level", runDamageNativeLevel},
                    {"area_level", source < 255 ? zoneSlots[source].configuredRow.wMonLvl[0] : 0},
                    {"component_offset", runDamageComponent},
                    {"before_raw", runDamageOriginal}, {"after_raw", runDamageApplied},
                    {"missile", runDamageMissile}} : json(nullptr)},
            {"native_map_monster", {{"applied", mapMonsterApplied},
                {"stock_existing", mapMonsterStockExisting},
                {"missing", mapMonsterMissing},
                {"unit_id", mapMonsterSampleUnit}, {"area", mapMonsterSampleArea},
                {"before_raw", mapMonsterSampleBefore},
                {"after_raw", mapMonsterSampleAfter}}},
            {"native_map_player", {{"area", mapPlayerAppliedArea},
                {"before_magic_find", mapPlayerBeforeMagicFind},
                {"after_magic_find", mapPlayerAfterMagicFind}}},
            {"native_map_context", {{"monster_stats", mapMonsterCount},
                {"player_stats", mapPlayerCount}, {"global_stats", mapGlobalCount}}}}},
        {"natural_hook", ServerMonsters::NaturalCounters()}};
}
static_assert(sizeof(LevelsTxt) == 0x220, "S13 Levels.txt row stride");
static_assert(offsetof(LevelsTxt, wMonLvl) == 0x10 &&
    offsetof(LevelsTxt, wMonLvlEx) == 0x16 &&
    offsetof(LevelsTxt, dwMonDen) == 0x1C &&
    offsetof(LevelsTxt, dwNumMon) == 0x32 &&
    offsetof(LevelsTxt, wMon) == 0x36 &&
    offsetof(LevelsTxt, wNMon) == 0x68 &&
    offsetof(LevelsTxt, wUMon) == 0x9A, "S13 loaded level columns");
bool ArenaBaseline(const LevelsTxt& row, int level, DWORD monsterCount) {
    if (UberArena(level)) return row.wLevelNo == level && row.nAct == 0;
    constexpr WORD sourceLevels[] = {2, 4, 5, 7};
    const WORD expected = level <= 16 ? sourceLevels[level - 13] : 2;
    if (row.wLevelNo != level || row.nAct != 0 ||
        row.wMonLvl[0] != expected ||
        row.wMonLvlEx[0] != expected || (row.dwNumMon & 0xff) != 3 ||
        (level >= 138 && (row.wMonLvlEx[1] != 37 || row.wMonLvlEx[2] != 78)))
        return false;
    for (unsigned difficulty = 0; difficulty < 3; ++difficulty)
        if (row.dwMonDen[difficulty] != 600) return false;
    for (unsigned index = 0; index < 3; ++index)
        if (row.wMon[index] >= monsterCount) return false;
    return true;
}
// Pinned D2Common ordinal 10459 / RVA 2D2C0 is __stdcall DWORD(DWORD);
// Stock numeric thresholds classify every 138..254 as Act V regardless of the
// loaded row. Keep portal routing in Act I even when Level 138 uses Act II data;
// its constructor _exit's on a cross-act pair, so install this scoped detour first.
using ActLookup = DWORD (__stdcall*)(DWORD);
ActLookup originalActLookup = nullptr;
bool actLookupInstalled = false;
DWORD __stdcall ScopedArenaAct(DWORD level) {
    if ((level >= 138 && level <= 254) || UberArena(level)) {
        sgptDataTable* table = Tables();
        if (table && table->pLevelsTxt && table->dwLevelsRecs > level &&
            table->pMonStatsTxt && table->dwMonStatsRecs &&
            Readable(table->pLevelsTxt + level, sizeof(LevelsTxt))) {
            const LevelsTxt& row = table->pLevelsTxt[level];
            if (ArenaBaseline(row, level, table->dwMonStatsRecs) ||
                (zoneRows == table->pLevelsTxt && zoneSlots[level].configured &&
                 !memcmp(&row, &zoneSlots[level].configuredRow, sizeof(row))))
                return 0;
        }
    }
    return originalActLookup(level);
}
// D2Common #10476 sets the room's processed bit before returning the DS1
// units. Keep that side effect, but never hand town presets to the server.
using RoomPresets = PresetUnit* (__stdcall*)(Room1*);
RoomPresets originalRoomPresets = nullptr;
// Forgotten Sands is the one outdoor Uber. The stock Act V outdoor pass
// normally fills its rectangle. In the Act I run both client and server can
// reach the grid constructor with a blank rectangle instead.
using InitArenaLevel = void (__stdcall*)(Level*);
InitArenaLevel originalInitArenaLevel = nullptr;
void __stdcall InitArenaLevelHook(Level* area) {
    if (area->dwLevelNo == 134 && !area->pRoom2First &&
        !area->dwSizeX && !area->dwSizeY) {
        const auto* table = Tables();
        if (table && table->dwLevelsRecs > 134 && table->pLevelsTxt[134].nAct == 0) {
            const auto* definition = reinterpret_cast<const DWORD*>(table->pLvlDefs + 134 * 0x9C);
            area->dwSizeX = definition[3];
            area->dwSizeY = definition[6];
            area->dwPosX = definition[9];
            area->dwPosY = definition[10];
        }
    }
    originalInitArenaLevel(area);
}
PresetUnit* __stdcall ArenaRoomPresets(Room1* room) {
    PresetUnit* units = originalRoomPresets(room);
    if (!units) return nullptr;
    const DWORD level = room->pRoom2->pLevel->dwLevelNo;
    if (level < zoneSlots.size() && zoneSlots[level].configured &&
        (zoneSlots[level].townAct || zoneSlots[level].suppressUberPresets)) return nullptr;
    return units;
}
bool InstallArenaActLookup(std::string& error) {
    if (actLookupInstalled) return true;
    if (!LabProfile::VerifyCommon(error)) return false;
    HMODULE common = GetModuleHandleA("D2Common.dll");
    const BYTE* entry = common ? reinterpret_cast<const BYTE*>(common) + 0x2D2C0 : nullptr;
    const BYTE signature[] = {0x8b,0x4c,0x24,0x04,0xb8,0x01,0,0,0,
        0x8d,0xa4,0x24,0,0,0,0};
    const bool readable = entry && Readable(entry, 17);
    const bool ordinalMatches = readable &&
        GetProcAddress(common, MAKEINTRESOURCEA(10459)) ==
            reinterpret_cast<FARPROC>(const_cast<BYTE*>(entry));
    bool knownHook = false;
    // The pinned offline runtime may replace this act prologue with an E8
    // thunk ending in RET 4. Chain only that observed executable call target.
    if (readable && !memcmp(entry, signature, 9) && entry[9] == 0xe8 &&
        entry[14] == 0xc2 && entry[15] == 0x04 && entry[16] == 0) {
        int32_t displacement;
        memcpy(&displacement, entry + 10, sizeof(displacement));
        const BYTE* destination = reinterpret_cast<const BYTE*>(
            reinterpret_cast<uintptr_t>(entry) + 14 +
            static_cast<uintptr_t>(displacement));
        MEMORY_BASIC_INFORMATION target{};
        const DWORD protection = VirtualQuery(destination, &target, sizeof(target))
            ? target.Protect & 0xff : 0;
        knownHook = target.State == MEM_COMMIT &&
            (protection == PAGE_EXECUTE || protection == PAGE_EXECUTE_READ ||
             protection == PAGE_EXECUTE_READWRITE ||
             protection == PAGE_EXECUTE_WRITECOPY);
    }
    if (!ordinalMatches || (memcmp(entry, signature, sizeof(signature)) && !knownHook)) {
        error = readable && !ordinalMatches
            ? "pinned S13 act lookup ordinal resolves to a different entry"
            : "pinned S13 act lookup entry prologue is modified or unreadable";
        return false;
    }
    sgptDataTable* table = Tables();
    if (!table || !table->pLevelsTxt || !table->pLvlDefs ||
        !table->pMonStatsTxt || !table->dwMonStatsRecs ||
        table->dwLevelsRecs < 255 || table->dwLevelsRecs > 1024 ||
        !Readable(table->pLevelsTxt, size_t(table->dwLevelsRecs) * sizeof(LevelsTxt)) ||
        !Readable(table->pLvlDefs, 255 * 0x9C))
        { error = "expanded arena compiler rows unavailable"; return false; }
    for (int level = 138; level <= 254; ++level)
        if (!ArenaBaseline(table->pLevelsTxt[level], level, table->dwMonStatsRecs)) {
            error = "expanded arena act profile differs at " + std::to_string(level); return false;
        }
    BYTE* presets = reinterpret_cast<BYTE*>(common) + 0x3C020;
    const BYTE prologue[] = {0x8b,0x44,0x24,0x04,0x85,0xc0,0x75,0x1f};
    if (GetProcAddress(common, MAKEINTRESOURCEA(10476)) != reinterpret_cast<FARPROC>(presets) ||
        !Readable(presets, sizeof(prologue)) || memcmp(presets, prologue, sizeof(prologue))) {
        error = "unexpected room preset accessor"; return false;
    }
    BYTE* initialize = reinterpret_cast<BYTE*>(common) + 0x2e360;
    const BYTE initCode[] = {0x56, 0x8b, 0x74, 0x24, 0x08, 0x8b, 0x86, 0xb4, 0x01, 0x00, 0x00};
    const auto* sands = reinterpret_cast<const DWORD*>(table->pLvlDefs + 134 * 0x9C);
    if (!Readable(initialize, sizeof(initCode)) || memcmp(initialize, initCode, sizeof(initCode)) ||
        sands[3] != 80 || sands[6] != 80 || sands[9] != 4000 || sands[10] != 1900) {
        error = "unrecognized Forgotten Sands level initializer or rectangle"; return false;
    }
    originalInitArenaLevel = reinterpret_cast<InitArenaLevel>(initialize);
    originalRoomPresets = reinterpret_cast<RoomPresets>(presets);
    originalActLookup = reinterpret_cast<ActLookup>(const_cast<BYTE*>(entry));
    if (DetourTransactionBegin() != NO_ERROR) {
        error = "cannot begin scoped act lookup detour"; return false;
    }
    if (DetourUpdateThread(GetCurrentThread()) != NO_ERROR) {
        DetourTransactionAbort(); error = "cannot update current thread for act detour"; return false;
    }
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (snapshot == INVALID_HANDLE_VALUE) {
        DetourTransactionAbort(); error = "cannot enumerate threads for act detour"; return false;
    }
    std::array<HANDLE, 1024> threads{};
    size_t used = 0;
    THREADENTRY32 thread{}; thread.dwSize = sizeof(thread);
    bool ok = Thread32First(snapshot, &thread) != 0;
    const DWORD process = GetCurrentProcessId(), current = GetCurrentThreadId();
    do {
        if (!ok) break;
        if (thread.th32OwnerProcessID != process || thread.th32ThreadID == current) continue;
        if (used == threads.size()) { ok = false; break; }
        HANDLE handle = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT |
            THREAD_SET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, thread.th32ThreadID);
        if (!handle) { ok = false; break; }
        if (GetProcessIdOfThread(handle) != process || DetourUpdateThread(handle) != NO_ERROR) {
            CloseHandle(handle); ok = false; break;
        }
        threads[used++] = handle;
    } while (Thread32Next(snapshot, &thread));
    const DWORD endError = GetLastError();
    CloseHandle(snapshot);
    if (!ok || endError != ERROR_NO_MORE_FILES ||
        DetourAttach(reinterpret_cast<void**>(&originalInitArenaLevel),
            reinterpret_cast<void*>(InitArenaLevelHook)) != NO_ERROR ||
        DetourAttach(reinterpret_cast<void**>(&originalRoomPresets),
            reinterpret_cast<void*>(ArenaRoomPresets)) != NO_ERROR ||
        DetourAttach(reinterpret_cast<void**>(&originalActLookup),
            reinterpret_cast<void*>(ScopedArenaAct)) != NO_ERROR) {
        DetourTransactionAbort();
        for (size_t i = 0; i < used; ++i) CloseHandle(threads[i]);
        error = "cannot attach scoped act lookup detour"; return false;
    }
    const LONG committed = DetourTransactionCommit();
    for (size_t i = 0; i < used; ++i) CloseHandle(threads[i]);
    if (committed != NO_ERROR) {
        error = "cannot commit scoped act lookup detour"; return false;
    }
    actLookupInstalled = true;
    return true;
}
bool UpdateLevelRow(LevelsTxt& row, const LevelsTxt& expected) {
    MEMORY_BASIC_INFORMATION region{};
    if (!VirtualQuery(&row, &region, sizeof(region)) || region.State != MEM_COMMIT ||
        (region.Protect & (PAGE_GUARD | PAGE_NOACCESS))) return false;
    DWORD previous = 0;
    if (!VirtualProtect(&row, sizeof(row), PAGE_READWRITE, &previous)) return false;
    row = expected;
    DWORD unused = 0;
    if (VirtualProtect(&row, sizeof(row), previous, &unused)) return true;
    // The write already occurred; never claim a successful configuration.
    return false;
}
// The Abyss uses same-act travel. That can skip D2Client's normal palette
// transition, leaving Fortress shadow index 225 bright pink in Act I.
using LoadActPalette = BOOL (__fastcall*)(BYTE);
LoadActPalette TownPaletteLoader() {
    const HMODULE win = GetModuleHandleA("D2Win.dll");
    if (!win) return nullptr;
    auto* entry = reinterpret_cast<BYTE*>(GetProcAddress(win, MAKEINTRESOURCEA(10065)));
    constexpr BYTE signature[] = {0x81,0xec,0x08,0x02,0,0,0x56,0x0f,0xb6,0xf1,0x46};
    if (entry != reinterpret_cast<BYTE*>(win) + 0xF2D0 ||
        !Readable(entry, sizeof(signature)) || memcmp(entry, signature, sizeof(signature)))
        return nullptr;
    return reinterpret_cast<LoadActPalette>(entry);
}
void UpdateArenaPalette(int level) {
    static int active = -1; // client thread only
    if (!IsGameReady()) { active = -1; return; }
    if (!level) level = 1; // Town after a same-game death.
    // Combat rooms (including the Harem) use the source campaign palette
    // too. townAct is a merchant binding, not the visual identity of a room.
    const int palette = level >= 13 && level <= 254 && zoneSlots[level].configured ?
        zoneSlots[level].configuredRow.nPal : 0;
    if (palette > 4 || palette == active || !PortalArea(D2CLIENT_GetPlayerUnit(), level)) return;
    if (auto load = TownPaletteLoader()) {
        load(static_cast<BYTE>(palette));
        active = palette;
    }
}
// Redirect only the committed arena; leave campaign rows and act routing alone.
struct TownBinding {
    DWORD level, index;
    BYTE* definitions;
    BYTE* presets;
    std::array<DWORD, 0x9C / 4> definition, activeDefinition;
    std::array<DWORD, 0x1B0 / 4> preset, activePreset;
};
std::vector<TownBinding> townBindings;
bool NeedsExtendedSlot(Pending::ZoneKind kind) {
    using Kind = Pending::ZoneKind;
    return kind == Kind::Merchant || kind == Kind::Imbue || kind == Kind::Malus;
}
const RoguelikeSummitGeometry::EventPreset* EventMap(const Pending::Zone& zone) {
    using namespace RoguelikeSummitGeometry;
    using Kind = Pending::ZoneKind;
    switch (zone.kind) {
    case Kind::Merchant: return zone.marketAct >= 1 && zone.marketAct <= 5 ? &kTowns[zone.marketAct - 1] : nullptr;
    case Kind::Malus: return &kBarracks;
    // Pre-randomization saves bound these two rooms to non-encounter hosts.
    case Kind::Chest: return zone.legacySummit ? &kPalace : nullptr;
    case Kind::Shrine: return zone.legacySummit ? &kCourtyard : nullptr;
    case Kind::Imbue: return &kImbueHall;
    default: return nullptr;
    }
}
bool PrepareEventMap(const sgptDataTable& table, DWORD level,
    const RoguelikeSummitGeometry::EventPreset& spec, TownBinding& binding) {
    if (level < 138 || level > 254 ||
        !table.pLvlDefs || !table.pLvlPrest || table.dwLvlPrestRecs > 8192 ||
        !Readable(table.pLvlPrest, table.dwLvlPrestRecs * 0x1B0) ||
        !Readable(table.pLvlDefs, 255 * 0x9C)) return false;
    const BYTE* town = nullptr;
    const BYTE* target = nullptr;
    for (DWORD i = 0; i < table.dwLvlPrestRecs; ++i) {
        const BYTE* row = table.pLvlPrest + i * 0x1B0;
        const DWORD id = *reinterpret_cast<const DWORD*>(row + 4);
        if (spec.module ? !id && *reinterpret_cast<const DWORD*>(row) == spec.module :
                id == spec.level) town = row;
        if (id == level) { target = row; binding.index = i; }
    }
    if (!town || !target ||
        *reinterpret_cast<const DWORD*>(town + 0x1AC) != spec.mask) return false;
    const auto* file = town + 0x44 + 60 * spec.fileIndex;
    if (memcmp(file, spec.path.data(), spec.path.size() + 1)) return false;
    binding.level = level;
    binding.definitions = table.pLvlDefs;
    binding.presets = table.pLvlPrest;
    memcpy(binding.definition.data(), table.pLvlDefs + level * 0x9C, 0x9C);
    memcpy(binding.preset.data(), target, 0x1B0);
    auto& def = binding.activeDefinition = binding.definition;
    const auto* source = reinterpret_cast<const DWORD*>(table.pLvlDefs + spec.level * 0x9C);
    const auto* shape = spec.module ? reinterpret_cast<const DWORD*>(town) : source;
    if (shape[spec.module ? 10 : 3] != spec.width || shape[spec.module ? 11 : 6] != spec.height ||
        source[13] != spec.type) return false;
    std::fill_n(def.begin() + 3, 3, spec.width);
    std::fill_n(def.begin() + 6, 3, spec.height);
    // Fit 84x84 Vaught slots above the Catacombs and keep automap 4*(x+y)+24 signed-16.
    if (spec.width > 44 || spec.height > 45) {
        const DWORD slot = level - 138;
        def[9] = 3600 + slot % 12 * 96;
        def[10] = 2200 + slot / 12 * 96;
    }
    def[13] = source[13];
    // Lut Gholein's sewer tiles require their warp art even with no links.
    std::fill_n(def.begin() + 0x48 / 4, 8, 0);
    std::copy_n(source + 0x68 / 4, 8, def.begin() + 0x68 / 4);
    def[0x88 / 4] = source[0x88 / 4]; // ambient light
    if (spec.level == RoguelikeSummitGeometry::kBarracks.level)
        def[0x88 / 4] = (def[0x88 / 4] & 0xffffff00u) | 112u;
    def[0x98 / 4] = source[0x98 / 4]; // LOS
    auto& preset = binding.activePreset;
    memcpy(preset.data(), town, 0x1B0);
    preset[0] = binding.preset[0];
    preset[1] = level;
    preset[10] = spec.width;
    preset[11] = spec.height;
    preset[16] = 1;
    memcpy(preset.data() + 17, file, 60);
    preset[12] = 0; // no town automap or scan markers
    preset[13] = 0;
    return true;
}
bool TownRowsOwned(const sgptDataTable& table, const TownBinding& b) {
    if (table.pLvlDefs != b.definitions || table.pLvlPrest != b.presets ||
        b.index >= table.dwLvlPrestRecs) return false;
    const auto* def = table.pLvlDefs + b.level * 0x9C;
    const auto* preset = table.pLvlPrest + b.index * 0x1B0;
    return Readable(def, 0x9C) && Readable(preset, 0x1B0) &&
        (!memcmp(def, b.activeDefinition.data(), 0x9C) || !memcmp(def, b.definition.data(), 0x9C)) &&
        (!memcmp(preset, b.activePreset.data(), 0x1B0) || !memcmp(preset, b.preset.data(), 0x1B0));
}
void SetTownRows(const TownBinding& b, bool active) {
    memcpy(b.definitions + b.level * 0x9C, (active ? b.activeDefinition : b.definition).data(), 0x9C);
    memcpy(b.presets + b.index * 0x1B0, (active ? b.activePreset : b.preset).data(), 0x1B0);
}
bool RestoreOwnedZoneRows(std::string& error, void* currentGame,
    std::string_view currentEpoch) {
    if (!zoneRows) return true;
    sgptDataTable* tables = Tables();
    if (!tables || !tables->pLevelsTxt || tables->dwLevelsRecs < 255 ||
        tables->dwLevelsRecs > 1024 ||
        !Readable(tables->pLevelsTxt, 255 * sizeof(LevelsTxt))) {
        error = "current game level table is unavailable"; return false;
    }
    if (zoneRows != tables->pLevelsTxt) {
        if (currentGame && currentGame == zoneGame &&
            currentEpoch == std::string_view(zoneEpoch)) {
            error = "active game level table changed unexpectedly"; return false;
        }
        // The owning session ended and its table was replaced: never inspect
        // or write the stale address, which may already contain unrelated data.
        return true;
    }
    for (const auto& binding : townBindings) {
        if (!TownRowsOwned(*tables, binding)) {
            error = "prior town map rows changed unexpectedly"; return false;
        }
    }
    for (int i = 13; i <= 254; ++i) {
        const ZoneSlot& slot = zoneSlots[i];
        if (!slot.configured) continue;
        const LevelsTxt& current = zoneRows[i];
        if (std::memcmp(&current, &slot.configuredRow, sizeof(LevelsTxt)) &&
            std::memcmp(&current, &slot.original, sizeof(LevelsTxt))) {
            error = "prior cave row changed unexpectedly"; return false;
        }
    }
    for (int i = 13; i <= 254; ++i) {
        const ZoneSlot& slot = zoneSlots[i];
        if (slot.configured &&
            std::memcmp(&zoneRows[i], &slot.original, sizeof(LevelsTxt)) &&
            !UpdateLevelRow(zoneRows[i], slot.original)) {
            error = "cannot restore prior game's cave row"; return false;
        }
    }
    for (const auto& binding : townBindings) SetTownRows(binding, false);
    return true;
}
bool ResetZoneRows(std::string& error, void* currentGame,
    std::string_view currentEpoch) {
    depthSnapshot.store({}, std::memory_order_release);
    if (!RestoreOwnedZoneRows(error, currentGame, currentEpoch)) return false;
    // A missing game context means Room2 pointers may already be gone; teardown
    // owns those allocations, so only release leases while the game is live.
    for (int level = 13; currentGame && level <= 254; ++level) {
        ZoneSlot& zone = zoneSlots[level];
        if (!zone.summitRoomLeaseCount) continue;
        for (size_t index = 0; index < runOwnedObjectCount; ++index) {
            const RunOwnedObject& owned = runOwnedObjects[index];
            if (owned.game == currentGame &&
                owned.area == static_cast<DWORD>(level)) {
                error = "owned objects must be removed before Summit room leases";
                return false;
            }
        }
        if (!ReleaseSummitRoomLeases(zone, error)) return false;
    }
    townBindings.clear();
    zoneSlots = {};
    for (auto& room : treasureTowerGuids)
        for (auto& guid : room) guid.store(0, std::memory_order_release);
    zoneGame = nullptr;
    zoneEpoch.clear();
    mapMonsterGame = nullptr;
    mapMonsterEpoch.clear();
    mapMonsterCount = mapPlayerCount = mapGlobalCount = 0;
    mapMonsterBytes = {};
    mapPlayerBytes = {};
    mapGlobalBytes = {};
    mapPlayerAppliedArea = 0;
    mapPlayerBeforeMagicFind = mapPlayerAfterMagicFind = 0;
    mapMonsterApplied = 0;
    mapMonsterStockExisting = 0;
    mapMonsterMissing = 0;
    mapMonsterSampleUnit = 0;
    mapMonsterSampleArea = 0;
    mapMonsterSampleBefore = 0;
    mapMonsterSampleAfter = 0;
    return true;
}
// S14 Patch #2's compiled affix table is authoritative; the roguelike keeps no
// duplicate of its 232 map rows or property functions.
std::array<RoguelikeAffixes::Candidate, 233> mapCatalog{};
unsigned mapCatalogCount = 0;
bool MapCatalog(std::string& error) {
    if (mapCatalogCount) return true;
    D2MagicAffixDataTbl* source = D2COMMON_10492_DATATBLS_GetMagicAffixDataTables();
    if (!source || !source->pMagicAffixTxt || !source->pMagicSuffix ||
        !source->pMagicPrefix || !source->pAutoMagic ||
        source->nMagicAffixTxtRecordCount <= 0 ||
        source->nMagicAffixTxtRecordCount > 32768 ||
        !Readable(source->pMagicAffixTxt,
            size_t(source->nMagicAffixTxtRecordCount) * sizeof(AutoMagicTxt))) {
        error = "native map-affix catalog unavailable"; return false;
    }
    unsigned prefixes = 0, suffixes = 0, count = 0;
    for (int index = 0; index < source->nMagicAffixTxtRecordCount; ++index) {
        const AutoMagicTxt* affix = source->pMagicAffixTxt + index;
        if (affix >= source->pAutoMagic || !affix->wSpawnable ||
            affix->wVersion != 1 || !affix->bFrequency) continue;
        unsigned tiers = 0;
        for (unsigned type : affix->wIType)
            if (type >= 106 && type <= 109) tiers |= 1u << (type - 106);
        for (unsigned type : affix->wEType)
            if (type >= 106 && type <= 109) tiers &= ~(1u << (type - 106));
        if (!tiers) continue;
        if (!affix->dwGroup || !affix->szName[0] || count >= 232) {
            error = "unexpected stock map-affix row"; return false;
        }
        // Stock T4 has no drop suffixes. Carry the T3 strengths forward for
        // Fortune, which replaces the stock drop effect in every focus.
        if (affix->dwGroup == 318 && (tiers & 4u)) tiers |= 8u;
        const bool prefix = affix >= source->pMagicPrefix;
        mapCatalog[count++] = {static_cast<unsigned>(index + 1),
            affix->dwGroup, tiers, affix->bFrequency,
            affix->nRare != 0, prefix};
        if (prefix) ++prefixes;
        else ++suffixes;
    }
    if (count != 232 || prefixes != 118 || suffixes != 114) {
        error = "pinned stock map-affix catalog diverged"; return false;
    }
    // S14 ItemStatCost ID 374 is the area-level property, but no enabled S14
    // map-tier affix rolls it. Add the property only to the zone catalog.
    mapCatalog[count++] = {kZoneAreaAffix, 0x10000, 0xF, 4, true, true};
    mapCatalogCount = count;
    return true;
}
// S13 D2GAME unit lookup/destructor are type-generic (item case 4 is
// explicitly handled at E20A0); the portal variant uses object case 2.
UnitAny* FindRolledItem(void* game, DWORD id) {
    const BYTE* server = reinterpret_cast<const BYTE*>(GetModuleHandleA("D2GAME.dll"));
    const BYTE* lookup = server ? server + 0xE03A0 : nullptr;
    if (!game || !lookup) return nullptr;
    UnitAny* item = nullptr;
    __asm {
        mov ecx, game
        mov edx, id
        mov eax, 4
        call lookup
        mov item, eax
    }
    return item && Readable(item, sizeof(UnitAny)) &&
        item->dwType == UNIT_ITEM && item->dwUnitId == id ? item : nullptr;
}
const BYTE* RolledItemRemovalServer(void* game, UnitAny* player) {
    const BYTE* server = reinterpret_cast<const BYTE*>(GetModuleHandleA("D2GAME.dll"));
    const BYTE* destructor = server ? server + 0xE20A0 : nullptr;
    const BYTE* sender = server ? server + 0x8A3E0 : nullptr;
    const BYTE destructorSignature[] = {0x55,0x56,0x57,0x8b,0xf9,0x33,0xed,0x3b,0xfd};
    const BYTE senderSignature[] = {0x53,0x55,0x8b,0x6c,0x24,0x10,0x56,0x8b,0xf0};
    if (!player || !player->pPlayerData ||
        !Readable(player->pPlayerData, 0xA0) ||
        !Readable(player->pPlayerData->pClient, 0x1C4) ||
        *reinterpret_cast<void**>(
            reinterpret_cast<BYTE*>(player->pPlayerData->pClient) + 0x1A8) != game ||
        !destructor || !Readable(destructor, sizeof(destructorSignature)) ||
        memcmp(destructor, destructorSignature, sizeof(destructorSignature)) ||
        !sender || !Readable(sender, sizeof(senderSignature)) ||
        memcmp(sender, senderSignature, sizeof(senderSignature))) return nullptr;
    return server;
}
bool RemoveRolledItem(void* game, UnitAny* player, UnitAny* item) {
    const BYTE* server = RolledItemRemovalServer(game, player);
    if (!server || !Readable(item, sizeof(UnitAny)) || item->dwType != UNIT_ITEM) return false;
    const BYTE* destructor = server + 0xE20A0;
    const BYTE* sender = server + 0x8A3E0;
    const DWORD id = item->dwUnitId;
    if (FindRolledItem(game, id) != item || item->dwMode != ITEM_MODE_ON_GROUND ||
        !player->pPath || !Readable(player->pPath, sizeof(Path)) ||
        player->pPath->pTargetUnit == item) return false;
    using RemoveUnit = void (__fastcall*)(void*, UnitAny*);
    reinterpret_cast<RemoveUnit>(const_cast<BYTE*>(destructor))(game, item);
    if (FindRolledItem(game, id)) return false;
    BYTE packet[6] = {0x0A, UNIT_ITEM, 0, 0, 0, 0};
    memcpy(packet + 2, &id, sizeof(id));
    void* client = player->pPlayerData->pClient;
    __asm {
        push 6
        lea ecx, packet
        push ecx
        mov eax, client
        call sender
    }
    return true;
}
using ApplyAffixRow = void (__stdcall*)(int, UnitAny*, UnitAny*, const AutoMagicTxt*, int, int);
ApplyAffixRow NativeAffixDispatcher() {
    const BYTE* server = reinterpret_cast<const BYTE*>(GetModuleHandleA("D2Game.dll"));
    HMODULE common = GetModuleHandleA("D2Common.dll");
    if (!server || !common) return nullptr;
    const auto apply = GetProcAddress(common, MAKEINTRESOURCEA(10996));
    if (!apply || !Readable(server + 0xf8674, sizeof(FARPROC)) ||
        *reinterpret_cast<const FARPROC*>(server + 0xf8674) != apply) return nullptr;
    return reinterpret_cast<ApplyAffixRow>(apply);
}
void ApplyZoneFocus(Pending::Zone& zone, bool maxLevel) {
    if (zone.kind != Pending::ZoneKind::Monster || zone.testOnly) return;
    RoguelikeAffixes::ApplyRewardFocus(zone.affixes, zone.reward, zone.depth, maxLevel);
    zone.magicFind = zone.affixes.magicFind;
}
// Ordinary native state lists end before the extended links/set aggregates.
// Check the actual stat array header and all referenced entries, not sizeof
// the extended struct, which can cross the end of the allocated region.
bool ReadableStatArray(const StatList* list, size_t limit) {
    return Readable(list, offsetof(StatList, pPrevLink)) &&
        list->wStatCount1 <= limit && (!list->wStatCount1 ||
        Readable(list->pStat, size_t(list->wStatCount1) * sizeof(Stat)));
}
bool ResolveMapRoll(void* game, UnitAny* player, unsigned depth,
    std::minstd_rand& random, RoguelikeAffixes::Roll& roll, std::string& error) {
    sgptDataTable* tables = Tables();
    const auto apply = NativeAffixDispatcher();
    if (!game || !player || !apply || !tables || !S14ItemStatCostLayoutValid(tables) ||
        !WssPropertiesTableValid(tables) || !player->pPath ||
        !player->pPath->pRoom1 || !player->pPath->pRoom1->Coll || !createItem) {
        error = "native map-item dispatcher or compiled stat metadata unavailable"; return false;
    }
    std::array<const AutoMagicTxt*, 3> rows{};
    unsigned count = 0;
    for (unsigned i = 0; i < roll.count; ++i) {
        const unsigned id = roll.modifiers[i].id;
        if (id == kZoneAreaAffix) continue;
        const AutoMagicTxt* affix = ZoneAffix(id);
        if (!affix || !affix->wSpawnable || !affix->bFrequency) {
            error = "selected stock map affix changed"; return false;
        }
        rows[count++] = affix;
    }
    if (count) {
        Room1* room = player->pPath->pRoom1;
        CollMap* collision = room->Coll;
        const uint64_t cells = uint64_t(collision->dwSizeGameX) * collision->dwSizeGameY;
        if (!cells || cells > 65536 ||
            !Readable(collision->pMapStart, size_t(cells) * sizeof(WORD))) {
            error = "native map-roll room collision unavailable"; return false;
        }
        int x = player->pPath->xPos, y = player->pPath->yPos;
        bool placed = false;
        for (int radius = 0; radius <= 4 && !placed; ++radius)
            for (int dy = -radius; dy <= radius && !placed; ++dy)
                for (int dx = -radius; dx <= radius && !placed; ++dx) {
                    const int px = x + dx, py = y + dy;
                    if (px < static_cast<int>(collision->dwPosGameX) ||
                        py < static_cast<int>(collision->dwPosGameY)) continue;
                    const unsigned cx = px - collision->dwPosGameX;
                    const unsigned cy = py - collision->dwPosGameY;
                    if (cx >= collision->dwSizeGameX || cy >= collision->dwSizeGameY ||
                        (collision->pMapStart[cy * collision->dwSizeGameX + cx] & 0x3E01)) continue;
                    x = px; y = py; placed = true;
                }
        if (!placed) { error = "no ground tile for native map roll"; return false; }
        const ItemsTxt* base = D2COMMON_GetItemText(737);
        if (!base || base->szCode[0] != 't' || base->szCode[1] != '1' ||
            base->szCode[2] != '1') {
            error = "pinned synthetic map item base changed"; return false;
        }
        Drop drop = {};
        drop.unit = player; drop.game = game; drop.level = (std::min)(99u, 20u + depth);
        drop.baseId = 737; drop.spawnType = ITEM_MODE_ON_GROUND;
        drop.x = x; drop.y = y; drop.room = room; drop.initFlags = 1;
        drop.format = *reinterpret_cast<WORD*>(static_cast<BYTE*>(game) + 0x78);
        // A t1m item cannot reliably reselect t2m–t4m rows. Let the map
        // catalog choose the rows once and PD2 roll their actual properties.
        drop.quality = 2;
        drop.seed = drop.itemSeed = random();
        drop.generationFlags = RoguelikeLoot::DropGenerationFlags(false);
        // A synthetic portal roll is not a monster drop, even while clearing Ubers.
        Create constructor = originalNaturalDrop ? originalNaturalDrop : createItem;
        UnitAny* item = constructor(game, &drop, 1);
        if (!item || !Readable(item, sizeof(UnitAny)) || !item->pItemData) {
            error = "native synthetic map item constructor failed"; return false;
        }
        bool resolved = item->dwType == UNIT_ITEM && item->dwTxtFileNo == 737 &&
            item->dwMode == ITEM_MODE_ON_GROUND &&
            item->pItemData->dwQuality == 2;
        for (unsigned i = 0; resolved && i < count; ++i)
            apply(0, nullptr, item, rows[i], 0, 0);
        StatList* modifiers = resolved ? D2COMMON_GetItemPropertyList(item, 0, 0x40) : nullptr;
        resolved = ReadableStatArray(modifiers, roll.stats.size()) && modifiers->wStatCount1;
        if (resolved)
            for (unsigned i = 0; i < modifiers->wStatCount1; ++i) {
                const Stat& entry = modifiers->pStat[i];
                if (entry.wStatIndex < 370 || entry.wStatIndex >= tables->dwItemStatCostRecs) {
                    resolved = false; break;
                }
                roll.stats[roll.statCount++] = {entry.wStatIndex, entry.wSubIndex,
                    tables->pItemStatCostTxt[entry.wStatIndex].dwDivide,
                    static_cast<int32_t>(entry.dwStatValue)};
            }
        if (!RemoveRolledItem(game, player, item)) {
            error = "temporary native map item could not be removed safely"; return false;
        }
        if (!resolved) { error = "native map item did not materialize all affix stats"; return false; }
    }
    for (unsigned i = 0; i < roll.count; ++i) {
        if (roll.modifiers[i].id != kZoneAreaAffix || depth >= 99) continue;
        if (roll.statCount == roll.stats.size()) {
            error = "native zone stat capacity exceeded"; return false;
        }
        roll.stats[roll.statCount++] = {374, 0, 2001,
            static_cast<int>((std::min)(99u - depth, 1u + (std::min)(depth / 10, 4u)))};
    }
    RoguelikeAffixes::ResolveStats(roll, depth);
    return true;
}
struct MapContext {
    std::array<BYTE, 0x400> monster, player;
    std::array<BYTE, 0xC0> global;
    WORD monsters = 0, players = 0, globals = 0;
};
bool ComposeMapContext(const RoguelikeAffixes::Roll& roll,
    MapContext& context, std::string& error) {
    for (unsigned i = 0; i < roll.statCount; ++i) {
        const auto& stat = roll.stats[i];
        BYTE* destination;
        WORD* count;
        size_t capacity;
        unsigned category = stat.category;
        if (category < 1000 || category == 0x400 || category == 3000) {
            destination = context.monster.data();
            count = &context.monsters; capacity = context.monster.size() / 8;
            if (category == 3000) category = stat.mapStat;
        } else if (category < 2000) {
            destination = context.player.data();
            count = &context.players; capacity = context.player.size() / 8;
            category -= 1000;
        } else if (category < 3000) {
            destination = context.global.data();
            count = &context.globals; capacity = context.global.size() / 8;
            category -= 2000;
        } else {
            error = "unsupported stock map-item stat category"; return false;
        }
        if (stat.category == 2005 &&
            (stat.mapStat != 498 || stat.value != 1)) {
            error = "stock Duplicated boss modifier changed"; return false;
        }
        if (*count == capacity || stat.mapStat > 0xFFFF || category > 0xFFFF ||
            stat.layer > 0xFFFF) {
            error = "stock map-affix context capacity or stat identity exceeded"; return false;
        }
        BYTE* record = destination + (*count)++ * 8;
        const DWORD header = (category << 16) |
            ((stat.category == 3000 || (stat.category < 1000 && stat.layer)) ?
                stat.layer : stat.mapStat);
        memcpy(record, &header, sizeof(header));
        memcpy(record + 4, &stat.value, sizeof(stat.value));
    }
    // S13 inserts into statlists sorted by target ID, then tags the entry at
    // its original ordinal with a source layer. Feed monster and player
    // records in target order to keep compound affixes attributed correctly.
    const auto sortRecords = [](BYTE* records, WORD count) {
        for (unsigned i = 1; i < count; ++i) {
            BYTE current[8];
            memcpy(current, records + i * 8, sizeof(current));
            DWORD header = 0;
            memcpy(&header, current, sizeof(header));
            unsigned index = i;
            while (index) {
                DWORD preceding = 0;
                memcpy(&preceding, records + (index - 1) * 8,
                    sizeof(preceding));
                if ((preceding >> 16) <= (header >> 16)) break;
                memcpy(records + index * 8, records + (index - 1) * 8, 8);
                --index;
            }
            memcpy(records + index * 8, current, sizeof(current));
        }
    };
    sortRecords(context.monster.data(), context.monsters);
    sortRecords(context.player.data(), context.players);
    return true;
}
struct LiveMapContext {
    BYTE* bytes;
    BYTE* monster = bytes + 0x1df8;
    BYTE* player = bytes + 0x21fa;
    BYTE* global = bytes + 0x2630;
    WORD* monsterCount = reinterpret_cast<WORD*>(bytes + 0x21f8);
    WORD* playerCount = reinterpret_cast<WORD*>(bytes + 0x25fa);
    WORD* globalCount = reinterpret_cast<WORD*>(bytes + 0x26f0);

    bool OwnedByRun(std::string_view epoch) const {
        return mapMonsterGame == bytes && mapMonsterEpoch == epoch &&
            *monsterCount == mapMonsterCount && *playerCount == mapPlayerCount &&
            *globalCount == mapGlobalCount &&
            !memcmp(monster, mapMonsterBytes.data(), size_t(mapMonsterCount) * 8) &&
            !memcmp(player, mapPlayerBytes.data(), size_t(mapPlayerCount) * 8) &&
            !memcmp(global, mapGlobalBytes.data(), size_t(mapGlobalCount) * 8);
    }
};
// The stock map-world function updates an existing region. Keep all three
// native game arrays live for its monster and player entry consumers; only
// replace a context that this run already owns in the same game/epoch.
bool ApplyMapContext(void* game, const std::string& epoch, int area,
    const RoguelikeAffixes::Roll& roll, int density, int level,
    int baselineDensity, std::string& error) {
    if (!game || area < 13 || area > 254 || !Readable(game, 0x26f2)) {
        error = "native map-affix game context unavailable"; return false;
    }
    std::string digest;
    if (!LabProfile::ModFileIdentity(digest)) {
        error = "pinned PD2 map-affix image unavailable"; return false;
    }
    MapContext next{};
    if (!ComposeMapContext(roll, next, error)) return false;
    const LiveMapContext live{static_cast<BYTE*>(game)};
    const auto& [bytes, monster, player, global, monsterCount, playerCount, globalCount] = live;
    if ((mapMonsterGame == game && mapMonsterEpoch == epoch)
            ? !live.OwnedByRun(epoch)
            : (*monsterCount || *playerCount || *globalCount)) {
        error = "another PD2 map-affix context owns this game"; return false;
    }
    BYTE* region = *reinterpret_cast<BYTE**>(bytes + 0xf0 + area * 4);
    if (!Readable(region, 0x2e4) ||
        *reinterpret_cast<DWORD*>(region + 0x2c0) != static_cast<DWORD>(area) ||
        *reinterpret_cast<DWORD*>(region + 0x2b8) != static_cast<DWORD>(baselineDensity) ||
        *reinterpret_cast<int*>(region + 0x2e0) != level - roll.areaLevel) {
        error = "stock map target region baseline changed"; return false;
    }
    const BYTE* module = reinterpret_cast<const BYTE*>(GetModuleHandleA("ProjectDiablo.dll"));
    const BYTE* entry = module ? module + 0x38b540 : nullptr;
    const BYTE signature[] = {0x55,0x8b,0xec,0x83,0xec,0x4c,0x56,0x8b,0xf2,0x57,0x8b,0xf9};
    if (!entry || !Readable(entry, sizeof(signature)) ||
        memcmp(entry, signature, sizeof(signature))) {
        error = "stock S14 map-world applicator changed"; return false;
    }
    MapContext previous;
    previous.monsters = *monsterCount;
    previous.players = *playerCount;
    previous.globals = *globalCount;
    memcpy(previous.monster.data(), monster, size_t(previous.monsters) * 8);
    memcpy(previous.player.data(), player, size_t(previous.players) * 8);
    memcpy(previous.global.data(), global, size_t(previous.globals) * 8);
    memcpy(monster, next.monster.data(), size_t(next.monsters) * 8);
    memcpy(player, next.player.data(), size_t(next.players) * 8);
    memcpy(global, next.global.data(), size_t(next.globals) * 8);
    *monsterCount = next.monsters;
    *playerCount = next.players;
    *globalCount = next.globals;
    std::array<BYTE, 0x2e4> regionBefore;
    memcpy(regionBefore.data(), region, regionBefore.size());
    const DWORD oldMultiplier = *reinterpret_cast<DWORD*>(bytes + 0x262c);
    if (next.globals) {
        // Its caller removes the third stack argument: fastcall RET 4 is
        // wrong for this pinned S13 function, even when it seems to work once.
        __asm {
            push 0
            mov edx, area
            mov ecx, game
            mov eax, entry
            call eax
            add esp, 4
        }
    } else {
        *reinterpret_cast<int*>(region + 0x2dc) = level;
        *reinterpret_cast<int*>(region + 0x2e0) = level;
    }
    *reinterpret_cast<DWORD*>(bytes + 0x262c) = oldMultiplier;
    const bool rosterValid = [&] {
        for (unsigned i = 0; i < roll.statCount; ++i) {
            const auto& stat = roll.stats[i];
            if (stat.category != 2003) continue;
            bool present = false;
            for (unsigned slot = 0; slot < region[0x12] && slot < 13; ++slot) {
                WORD monsterClass;
                memcpy(&monsterClass, region + 0x14 + slot * 0x34, sizeof(monsterClass));
                if (monsterClass == stat.value) { present = true; break; }
            }
            if (!present) return false;
        }
        return true;
    }();
    if (*reinterpret_cast<DWORD*>(region + 0x2b8) != static_cast<DWORD>(density) ||
        *reinterpret_cast<int*>(region + 0x2dc) != level ||
        *reinterpret_cast<int*>(region + 0x2e0) != level || !rosterValid) {
        memcpy(region, regionBefore.data(), regionBefore.size());
        memcpy(monster, previous.monster.data(), size_t(previous.monsters) * 8);
        memcpy(player, previous.player.data(), size_t(previous.players) * 8);
        memcpy(global, previous.global.data(), size_t(previous.globals) * 8);
        *monsterCount = previous.monsters;
        *playerCount = previous.players;
        *globalCount = previous.globals;
        error = "native map-world density, area level or added-monster roster disagrees with roll";
        return false;
    }
    mapMonsterGame = game;
    mapMonsterEpoch = epoch;
    mapMonsterCount = next.monsters;
    mapPlayerCount = next.players;
    mapGlobalCount = next.globals;
    memcpy(mapMonsterBytes.data(), monster, size_t(next.monsters) * 8);
    memcpy(mapPlayerBytes.data(), player, size_t(next.players) * 8);
    memcpy(mapGlobalBytes.data(), global, size_t(next.globals) * 8);
    return true;
}
// Stock MapPlayer uses these lazy imports for state 0xC6; verify their
// IAT-backed wrappers before reusing the same lifecycle for a resistance-only list.
bool ProjectDiabloImportThunk(const BYTE* module, DWORD functionRva, DWORD importRva, DWORD tableRva) {
    if (!module) return false;
    const BYTE* thunk = module + functionRva;
    if (!Readable(thunk, 22) || !Readable(module + importRva, sizeof(DWORD))) return false;
    DWORD importSlot = 0, tableSlot = 0;
    memcpy(&importSlot, thunk + 2, sizeof(importSlot));
    memcpy(&tableSlot, thunk + 18, sizeof(tableSlot));
    return thunk[0] == 0x83 && thunk[1] == 0x3d && thunk[6] == 0 &&
        thunk[15] == 0x8b && thunk[16] == 0x14 && thunk[17] == 0x85 &&
        importSlot == reinterpret_cast<DWORD>(module + importRva) && tableSlot == reinterpret_cast<DWORD>(module + tableRva);
}
bool ZoneResistanceReleaseApiReady(const BYTE* module) {
    return ProjectDiabloImportThunk(module, 0x30c540, 0x5eaa1c, 0x4a8b9c) &&
        ProjectDiabloImportThunk(module, 0x30bdc0, 0x5eb93c, 0x49b2d0) &&
        ProjectDiabloImportThunk(module, 0x30bd90, 0x5eabfc, 0x49b548);
}
bool ZoneResistanceStateApiReady(const BYTE* module) {
    return ZoneResistanceReleaseApiReady(module) &&
        ProjectDiabloImportThunk(module, 0x30c6c0, 0x5eaea4, 0x4a8704) &&
        ProjectDiabloImportThunk(module, 0x30c840, 0x5ec1f0, 0x49b288) &&
        ProjectDiabloImportThunk(module, 0x312360, 0x5ea2ac, 0x4a8964);
}
StatList* AllocateZoneResistanceState(void* game, UnitAny* player,
    const BYTE* module, std::string& error) {
    if (!game || !player || player->dwType != UNIT_PLAYER ||
        !ZoneResistanceStateApiReady(module)) {
        error = "pinned native player resistance-state helpers unavailable";
        return nullptr;
    }
    const BYTE* gameBytes = static_cast<const BYTE*>(game);
    if (!Readable(gameBytes + 0x1c, sizeof(void*))) {
        error = "native player resistance-state pool unavailable";
        return nullptr;
    }
    // A zero FOG pool handle selects its default pool for both allocation and free.
    // Match the native flags, initial state, and player owner identity.
    void* pool = *reinterpret_cast<void* const*>(gameBytes + 0x1c);
    StatList* state = D2COMMON_AllocatePropertyList(
        pool, 0x8, 0, player->dwType, player->dwUnitId);
    if (!state) {
        error = "native player resistance-state allocation failed";
        return nullptr;
    }
    using SetStateListId = void (__stdcall*)(StatList*, DWORD);
    reinterpret_cast<SetStateListId>(
        const_cast<BYTE*>(module + 0x30c6c0))(state, 0xc6);
    return state;
}
bool SetZoneResistancePenalty(StatList* state, int penalty,
    std::string& error) {
    if (penalty >= 0 || !ReadableStatArray(state, 256)) {
        error = "invalid native player resistance-state update";
        return false;
    }
    const int stats[] = {
        STAT_FIRERESIST, STAT_COLDRESIST,
        STAT_LIGHTNINGRESIST, STAT_POISONRESIST
    };
    int original[sizeof(stats) / sizeof(stats[0])]{};
    for (size_t i = 0; i < sizeof(stats) / sizeof(stats[0]); ++i)
        original[i] = D2COMMON_GetStatValueFromStatList(state, stats[i], 0);
    for (size_t i = 0; i < sizeof(stats) / sizeof(stats[0]); ++i) {
        const int updated = original[i] + penalty;
        if (!D2COMMON_SetPropertyStat(state, stats[i], updated, 0) ||
            D2COMMON_GetStatValueFromStatList(state, stats[i], 0) != updated) {
            for (size_t restore = 0; restore < sizeof(stats) / sizeof(stats[0]); ++restore)
                D2COMMON_SetPropertyStat(state, stats[restore], original[restore], 0);
            error = "native elemental resistance state update failed";
            return false;
        }
    }
    return true;
}
bool AttachZoneResistanceState(UnitAny* player, StatList* state,
    const BYTE* module, std::string& error) {
    if (!player || !state || !ZoneResistanceStateApiReady(module)) {
        error = "pinned native player resistance-state helpers unavailable";
        return false;
    }
    // Match the native order: register callback, attach, refresh, then activate.
    using SetStateListCallback = void (__stdcall*)(StatList*, void*);
    reinterpret_cast<SetStateListCallback>(
        const_cast<BYTE*>(module + 0x30c840))(
            state, const_cast<BYTE*>(module + 0x312360));
    D2COMMON_AttachPropertyList(player, state, TRUE);
    using Refresh = void (__stdcall*)(UnitAny*);
    reinterpret_cast<Refresh>(
        const_cast<BYTE*>(module + 0x30bd90))(player);
    using SetUnitState = void (__stdcall*)(UnitAny*, DWORD, BOOL);
    reinterpret_cast<SetUnitState>(
        const_cast<BYTE*>(module + 0x30bdc0))(player, 0xc6, TRUE);
    if (D2COMMON_GetStateStatList(player, 0xc6) != state ||
        !D2COMMON_GetUnitState(player, 0xc6)) {
        error = "native player resistance state did not activate";
        return false;
    }
    return true;
}
void FreePropertyList(StatList* list, const BYTE* module) {
    using Release = void (__stdcall*)(StatList*);
    reinterpret_cast<Release>(const_cast<BYTE*>(module + 0x30c540))(list);
}
bool ReleaseZoneResistanceState(UnitAny* player, StatList* state,
    const BYTE* module, std::string& error) {
    if (!player || !state || !ZoneResistanceReleaseApiReady(module)) {
        error = "pinned native player-state cleanup unavailable";
        return false;
    }
    using Refresh = void (__stdcall*)(UnitAny*);
    using SetUnitState = void (__stdcall*)(UnitAny*, DWORD, BOOL);
    FreePropertyList(state, module);
    reinterpret_cast<Refresh>(
        const_cast<BYTE*>(module + 0x30bd90))(player);
    if (D2COMMON_GetStateStatList(player, 0xc6)) {
        error = "native player zone state survived cleanup";
        return false;
    }
    if (D2COMMON_GetUnitState(player, 0xc6)) {
        reinterpret_cast<SetUnitState>(
            const_cast<BYTE*>(module + 0x30bdc0))(player, 0xc6, FALSE);
        reinterpret_cast<Refresh>(
            const_cast<BYTE*>(module + 0x30bd90))(player);
        if (D2COMMON_GetUnitState(player, 0xc6)) {
            error = "native player zone-state flag survived cleanup";
            return false;
        }
    }
    return true;
}
void AppendZoneResistanceCleanupError(UnitAny* player, StatList* state,
    const BYTE* module, std::string& error) {
    std::string cleanupError;
    if (!ReleaseZoneResistanceState(player, state, module, cleanupError))
        error += "; resistance-state rollback failed: " + cleanupError;
}
bool IsBankedTomeItem(const ItemData* item, const ItemsTxt* base) {
    return item && base &&
        RoguelikeDepthMagic::TomeIdentity(item->dwQuality, base->szCode);
}
bool ForgeEligibleEffects(UnitAny* player,
    std::array<bool, RoguelikeProgression::forgeEffectCount>& excluded,
    std::string& error) {
    excluded.fill(false);
    Inventory* inventory = player ? player->pInventory : nullptr;
    if (!Readable(inventory, sizeof(Inventory)) ||
        inventory->dwSignature != 0x01020304 || inventory->pOwner != player) {
        error = "Forge inventory ownership invalid";
        return false;
    }
    unsigned visited = 0, tomeCount = 0;
    for (UnitAny* item = D2COMMON_GetItemFromInventory(inventory); item;
         item = D2COMMON_GetNextItemFromInventory(item)) {
        if (++visited > 4096 || !Readable(item, sizeof(UnitAny)) ||
            item->dwType != UNIT_ITEM ||
            !Readable(item->pItemData, sizeof(ItemData)) ||
            item->pItemData->pOwnerInventory != inventory) {
            error = "Forge inventory item chain invalid";
            return false;
        }
        const ItemData* data = item->pItemData;
        if (item->dwMode != ITEM_MODE_INV_STASH_CUBE_STORE) continue;
        const bool carried = data->ItemLocation == STORAGE_INVENTORY ||
            data->ItemLocation == STORAGE_CUBE;
        if (!carried && data->ItemLocation != STORAGE_STASH) continue;
        const ItemsTxt* text = D2COMMON_GetItemText(item->dwTxtFileNo);
        if (!Readable(text, sizeof(ItemsTxt))) {
            error = "Forge inventory item base unreadable";
            return false;
        }
        for (unsigned effect = 0;
             effect < RoguelikeProgression::forgeEffectCount; ++effect) {
            const char* token = RoguelikeProgression::ForgeToken(
                static_cast<RoguelikeProgression::ForgeEffect>(effect));
            if (data->dwQuality == 2 && !memcmp(text->szCode, token, 3) &&
                (text->szCode[3] == ' ' || text->szCode[3] == '\0'))
                excluded[effect] = true;
        }
        if (!carried || !IsBankedTomeItem(data, text)) continue;
        if (++tomeCount > 1) {
            error = "multiple owned normal Tomes make Forge eligibility ambiguous";
            return false;
        }
        const auto learned = RoguelikeDepthMagic::ReadTome([item](unsigned stat) {
            return D2COMMON_GetUnitStat(item, stat, 0);
        });
        for (size_t i = 0; i < learned.size(); ++i)
            if (learned[i]) excluded[i] = true;
    }
    // The bounded owned-item chain is authoritative, not the cached item count.
    for (const ZoneSlot& zone : zoneSlots)
        if (zone.configured && zone.kind == Pending::ZoneKind::Forge &&
            zone.forgeTokenDropped && zone.forgeSelection >= 0 &&
            static_cast<unsigned>(zone.forgeSelection) < excluded.size())
            excluded[static_cast<unsigned>(zone.forgeSelection)] = true;
    error.clear();
    return tomeCount == 1;
}
bool ForgeAwardResolved(UnitAny* player, unsigned effect,
    bool& resolved, std::string& error) {
    resolved = false;
    if (effect >= RoguelikeProgression::forgeEffectCount) {
        error = "Forge selection is outside the effect registry";
        return false;
    }
    Inventory* inventory = player ? player->pInventory : nullptr;
    if (!Readable(inventory, sizeof(Inventory)) ||
        inventory->dwSignature != 0x01020304 || inventory->pOwner != player) {
        error = "Forge award inventory ownership invalid";
        return false;
    }
    unsigned visited = 0, tomeCount = 0;
    bool ownedToken = false, markerApplied = false;
    for (UnitAny* item = D2COMMON_GetItemFromInventory(inventory); item;
         item = D2COMMON_GetNextItemFromInventory(item)) {
        if (++visited > 4096 || !Readable(item, sizeof(UnitAny)) ||
            item->dwType != UNIT_ITEM ||
            !Readable(item->pItemData, sizeof(ItemData)) ||
            item->pItemData->pOwnerInventory != inventory) {
            error = "Forge award inventory item chain invalid";
            return false;
        }
        const ItemData* data = item->pItemData;
        if (item->dwMode != ITEM_MODE_INV_STASH_CUBE_STORE) continue;
        if (data->ItemLocation != STORAGE_INVENTORY &&
            data->ItemLocation != STORAGE_CUBE &&
            data->ItemLocation != STORAGE_STASH) continue;
        const ItemsTxt* text = D2COMMON_GetItemText(item->dwTxtFileNo);
        if (!Readable(text, sizeof(ItemsTxt))) {
            error = "Forge award item base unreadable";
            return false;
        }
        const char* token = RoguelikeProgression::ForgeToken(
            static_cast<RoguelikeProgression::ForgeEffect>(effect));
        ownedToken = ownedToken ||
            (data->dwQuality == 2 && !memcmp(text->szCode, token, 3) &&
             (text->szCode[3] == ' ' || text->szCode[3] == '\0'));
        if (!IsBankedTomeItem(data, text)) continue;
        if (++tomeCount > 1) {
            error = "multiple owned normal Tomes make Forge reconciliation ambiguous";
            return false;
        }
        const auto& registered = RoguelikeDepthMagic::kEffects[effect];
        markerApplied =
            (RoguelikeDepthMagic::BankMask(registered.charmStatId,
                D2COMMON_GetUnitStat(item, registered.charmStatId, 0)) &
                registered.charmBit) != 0;
    }
    resolved = ownedToken || markerApplied;
    error.clear();
    return true;
}
bool ReconcileForgeAward(void* game, UnitAny* player, ZoneSlot& zone,
    std::string& error) {
    if (!RoguelikeProgression::ForgeChoiceReopensPortals(
            zone.forgeSelection, zone.forgeTokenDropped) ||
        static_cast<unsigned>(zone.forgeSelection) >=
            RoguelikeProgression::forgeEffectCount ||
        !zone.forgeTokenId) {
        error = "Forge has an uncertain committed selection";
        return false;
    }
    const unsigned effect = static_cast<unsigned>(zone.forgeSelection);
    UnitAny* previous = FindRolledItem(game, zone.forgeTokenId);
    if (previous) {
        if (previous->dwType == UNIT_ITEM &&
            !Readable(previous->pItemData, sizeof(ItemData))) {
            error = "saved Forge token item data is unreadable";
            return false;
        }
        if (previous->dwType == UNIT_ITEM &&
            previous->pItemData->dwQuality == 2) {
            const ItemsTxt* base = D2COMMON_GetItemText(previous->dwTxtFileNo);
            if (!Readable(base, sizeof(ItemsTxt))) {
                error = "saved Forge token base is unreadable";
                return false;
            }
            const char* code = RoguelikeProgression::ForgeToken(
                static_cast<RoguelikeProgression::ForgeEffect>(effect));
            if (!memcmp(base->szCode, code, 3) &&
                (base->szCode[3] == ' ' || base->szCode[3] == '\0')) {
                error.clear();
                return true;
            }
        }
    }
    bool resolved = false;
    if (!ForgeAwardResolved(player, effect, resolved, error)) return false;
    if (resolved) {
        error.clear();
        return true;
    }
    const int playerLevel = MarketCharacterLevel();
    if (playerLevel < 1 || playerLevel > 99) {
        error = "Forge token reissue level is invalid";
        return false;
    }
    const DWORD entropy = GetTickCount() ^ player->dwUnitId ^
        zone.forgeTokenId ^ static_cast<DWORD>(runActiveSerial);
    json token = DropForgeToken(game, player, effect, playerLevel, entropy);
    if (!token.value("ok", false)) {
        error = token.value("cleanup_uncertain", false) ?
            "Forge token reissue cleanup is uncertain" :
            "Forge token reissue failed safely";
        return false;
    }
    zone.forgeTokenId = token["item_id"].get<DWORD>();
    error.clear();
    return true;
}


bool PrepareForgeOffer(UnitAny* player, std::minstd_rand& random,
    Pending::Zone& zone, std::string& error) {
    std::array<bool, RoguelikeProgression::forgeEffectCount> excluded{};
    if (!ForgeEligibleEffects(player, excluded, error)) return false;
    std::array<RoguelikeProgression::ForgeEffect, 3> selected{};
    const unsigned count = RoguelikeProgression::SelectForgeEffects(
        excluded, random, selected);
    if (!count) {
        error = "no eligible Tome upgrades remain";
        return false;
    }
    zone.kind = Pending::ZoneKind::Forge;
    zone.classId = 5;
    zone.density = 0;
    zone.densityBaseline = 0;
    zone.magicFind = 0;
    zone.monsterClasses.fill(0);
    zone.monsterClassCount = 0;
    zone.affixes = {};
    zone.forgeEffects.fill(0);
    zone.forgeObjectIds.fill(0);
    zone.forgeCount = count;
    zone.forgeSelection = -1;
    zone.forgeTokenDropped = false;
    for (unsigned index = 0; index < count; ++index)
        zone.forgeEffects[index] = static_cast<std::uint8_t>(selected[index]);
    error.clear();
    return true;
}


// Both the server accumulator and client pulse recognize the same carried grid.
bool ValidCarriedDepthCharm(UnitAny* item, Inventory* inventory,
    UnitAny* player, const ItemsTxt*& text) {
    if (item->dwMode != ITEM_MODE_INV_STASH_CUBE_STORE ||
        item->pItemData->ItemLocation != STORAGE_INVENTORY) return false;
    text = D2COMMON_GetItemText(item->dwTxtFileNo);
    if (!Readable(text, sizeof(ItemsTxt)) ||
        !RoguelikeDepthMagic::CharmCode(text->szCode) ||
        !Readable(item->pItemPath, sizeof(ItemPath)) ||
        !text->binvwidth || !text->binvheight ||
        item->pItemPath->dwPosX >= 10 ||
        text->binvwidth > 10 - item->pItemPath->dwPosX ||
        item->pItemPath->dwPosY < 4 || item->pItemPath->dwPosY >= 8 ||
        text->binvheight > 8 - item->pItemPath->dwPosY ||
        !D2COMMON_10244_CheckRequirements(item, player, FALSE, nullptr, nullptr, nullptr))
        return false;
    return item->pItemData->pOwnerInventory == inventory;
}
// Affix identities persist even when their TXT rows emit no native stat.
// Only player-owned storage-page charms contribute carried depth modifiers.
bool OwnedDepthCoefficients(UnitAny* player, DepthCoefficients& coefficients,
    std::string& error) {
    coefficients = {};
    Inventory* inventory = player->pInventory;
    if (!Readable(inventory, sizeof(Inventory)) ||
        inventory->dwSignature != 0x01020304 ||
        inventory->pOwner != player) {
        error = "depth modifier inventory ownership invalid";
        return false;
    }
    unsigned visited = 0;
    for (UnitAny* item = D2COMMON_GetItemFromInventory(inventory); item;
         item = D2COMMON_GetNextItemFromInventory(item)) {
        if (++visited > 4096 || !Readable(item, sizeof(UnitAny)) ||
            item->dwType != UNIT_ITEM ||
            !Readable(item->pItemData, sizeof(ItemData)) ||
            item->pItemData->pOwnerInventory != inventory) {
            error = "depth modifier item chain invalid";
            return false;
        }
        const ItemData* data = item->pItemData;
        if (item->dwMode == ITEM_MODE_EQUIPPED &&
            data->NodePage == NODEPAGE_EQUIP &&
            data->ItemLocation == STORAGE_NULL) {
            const auto matches = RoguelikeDepthMagic::Counts(
                RoguelikeDepthMagic::kEffects, data->wPrefix, data->wSuffix);
            for (size_t i = 0; i < matches.size(); ++i) {
                if (matches[i] > 1) {
                    error = "duplicate depth affix on one equipped item";
                    return false;
                }
                coefficients.gear[i] += matches[i];
            }
        } else {
            const ItemsTxt* text = nullptr;
            if (!ValidCarriedDepthCharm(item, inventory, player, text)) continue;
            if (IsBankedTomeItem(data, text)) {
                const auto learned = RoguelikeDepthMagic::ReadTome([item](unsigned stat) {
                    return D2COMMON_GetUnitStat(item, stat, 0);
                });
                for (size_t i = 0; i < learned.size(); ++i)
                    coefficients.inscriptions[i] += learned[i];
            } else if (RoguelikeDepthMagic::LegacyCharmCode(text->szCode)) {
                const unsigned mask = RoguelikeDepthMagic::LegacyCharmMask(
                    D2COMMON_GetUnitStat(item, RoguelikeDepthMagic::kLegacyCharmStatId, 0));
                using RoguelikeProgression::ForgeEffect;
                coefficients.gear[static_cast<unsigned>(ForgeEffect::MagicFind)] += (mask & 1u) != 0;
                coefficients.gear[static_cast<unsigned>(ForgeEffect::Experience)] += (mask & 2u) != 0;
            }
        }
    }
    // The bounded native iterator defines membership; dwItemCount is not
    // a reliable cardinality for this traversal during inventory changes.
    return true;
}
bool SetDepthDeltas(StatList* state, const DepthValues& previous,
    const DepthValues& target, std::string& error) {
    struct Change { unsigned stat; int original; int next; };
    std::array<Change, RoguelikeDepthMagic::kEffects.size() * 4> changes;
    size_t count = 0;
    for (size_t i = 0; i < target.size(); ++i) {
        if (previous[i] == target[i]) continue;
        const auto& effect = RoguelikeDepthMagic::kEffects[i];
        const std::array<unsigned, 4> stats = {
            effect.statId, effect.extraStats[0], effect.extraStats[1], effect.extraStats[2]};
        for (size_t index = 0; index < stats.size(); ++index) {
            const unsigned stat = stats[index];
            if (index && !stat) continue;
            const int delta = target[i] - previous[i];
            const int original = D2COMMON_GetStatValueFromStatList(state, stat, 0);
            changes[count++] = {stat, original, original + delta};
        }
    }
    for (size_t i = 0; i < count; ++i) {
        const auto& change = changes[i];
        if (D2COMMON_SetPropertyStat(state, change.stat, change.next, 0) &&
            D2COMMON_GetStatValueFromStatList(state, change.stat, 0) == change.next)
            continue;
        bool restored = true;
        for (size_t j = 0; j <= i; ++j) {
            const auto& rollback = changes[j];
            if (!D2COMMON_SetPropertyStat(state, rollback.stat, rollback.original, 0) ||
                D2COMMON_GetStatValueFromStatList(state, rollback.stat, 0) != rollback.original)
                restored = false;
        }
        error = restored ? "depth modifier stat update failed" :
            "depth modifier stat update and rollback failed";
        return false;
    }
    return true;
}
bool RetireDepthMagic(void* game, UnitAny* player, int area,
    std::string& error) {
    depthSnapshot.store({}, std::memory_order_release);
    if (!depthMagic.area) return true;
    if (!game || !player || depthMagic.game != game ||
        depthMagic.playerId != player->dwUnitId || depthMagic.area != area) {
        error = "depth modifier state owner changed";
        return false;
    }
    StatList* state = D2COMMON_GetStateStatList(player, 0xc6);
    if (state && state != depthMagic.list) {
        error = "depth modifier stat list changed before retirement";
        return false;
    }
    if (state && !SetDepthDeltas(state, depthMagic.bonus, {}, error)) return false;
    depthMagic = {};
    depthMagicActive.store(false, std::memory_order_release);
    return true;
}
bool ValidateDepthOwner(void* game, UnitAny* player, std::string& error) {
    if (!depthMagic.area) return true;
    if (depthMagic.game != game || depthMagic.playerId != player->dwUnitId) {
        depthMagic = {}; // The old game/player owns and frees its old list.
        depthMagicActive.store(false, std::memory_order_release);
    } else if (depthMagic.runSerial != runActiveSerial) {
        if (D2COMMON_GetStateStatList(player, 0xc6)) {
            error = "previous run depth state remains attached";
            return false;
        }
        depthMagic = {}; // Native death already removed the old list.
        depthMagicActive.store(false, std::memory_order_release);
    }
    return true;
}
bool ApplyZonePlayer(void* game, UnitAny* player, int area, std::string& error);
bool ApplyDepthState(void* game, UnitAny* player, int area,
    const DepthValues& target, std::string& error) {
    StatList* state = D2COMMON_GetStateStatList(player, 0xc6);
    // If native cleanup discarded the entire list, first rebuild the zone
    // (including its penalty), then add the full bonus, not the old delta.
    if (depthMagic.area && !state) {
        depthMagic = {};
        depthMagicActive.store(false, std::memory_order_release);
        if (mapPlayerAppliedArea == area) {
            mapPlayerAppliedArea = 0;
            if (!ApplyZonePlayer(game, player, area, error)) return false;
            state = D2COMMON_GetStateStatList(player, 0xc6);
        }
    }
    if (depthMagic.area && state != depthMagic.list) {
        error = "depth modifier state was replaced";
        return false;
    }
    if (depthMagic.area && depthMagic.bonus == target) return true;
    if (!depthMagic.area && target == DepthValues{}) return true;
    const BYTE* module = reinterpret_cast<const BYTE*>(
        GetModuleHandleA("ProjectDiablo.dll"));
    if (!ZoneResistanceStateApiReady(module)) {
        error = "depth modifier native state helpers unavailable";
        return false;
    }
    bool created = false;
    if (!state) {
        state = AllocateZoneResistanceState(game, player, module, error);
        if (!state) return false;
        created = true;
    }
    if (!SetDepthDeltas(state, depthMagic.bonus, target, error)) {
        if (created) AppendZoneResistanceCleanupError(player, state, module, error);
        return false;
    }
    if (created) {
        if (!AttachZoneResistanceState(player, state, module, error)) {
            AppendZoneResistanceCleanupError(player, state, module, error);
            return false;
        }
    } else {
        using Refresh = void (__stdcall*)(UnitAny*);
        reinterpret_cast<Refresh>(const_cast<BYTE*>(module + 0x30bd90))(player);
    }
    depthMagic = {game, player->dwUnitId, state, area, runActiveSerial, target};
    depthMagicActive.store(target != DepthValues{}, std::memory_order_release);
    return true;
}
bool RetireDeadDepthMagic(void* game, UnitAny* player, std::string& error) {
    depthSnapshot.store({}, std::memory_order_release);
    StatList* attached = D2COMMON_GetStateStatList(player, 0xc6);
    if (depthMagic.game == game &&
        depthMagic.playerId == player->dwUnitId && depthMagic.area &&
        attached == depthMagic.list) {
        if (!RetireDepthMagic(game, player, depthMagic.area, error)) return false;
        const BYTE* module = reinterpret_cast<const BYTE*>(
            GetModuleHandleA("ProjectDiablo.dll"));
        if (!ReleaseZoneResistanceState(player, attached, module, error)) return false;
    }
    // Native death cleanup may have freed the list before this packet.
    depthMagic = {};
    depthMagicActive.store(false, std::memory_order_release);
    return true;
}
SheetValues ReadZoneSheet(UnitAny* player) {
    SheetValues result{};
    StatList* state = D2COMMON_GetStateStatList(player, 0xc6);
    if (state)
        for (size_t i = 0; i < result.size(); ++i)
            result[i] = D2COMMON_GetStatValueFromStatList(state, kSheetStats[i], 0);
    return result;
}
bool RefreshDepthMagic(void* game, UnitAny* player, std::string& error) {
    if (!game || !player || player->dwType != UNIT_PLAYER ||
        runGame.load(std::memory_order_acquire) != game ||
        runPlayer != player || runEpoch.empty()) {
        depthSnapshot.store({}, std::memory_order_release);
        return true;
    }
    if (player->dwMode == PLAYER_MODE_DEATH ||
        player->dwMode == PLAYER_MODE_DEAD)
        return RetireDeadDepthMagic(game, player, error);
    if (!ValidateDepthOwner(game, player, error)) {
        depthSnapshot.store({}, std::memory_order_release);
        return false;
    }
    const int area = runStage.load(std::memory_order_acquire);
    if (!PortalArea(player, area) ||
        (area != 20 && (area < 13 || area > 254 ||
          !zoneSlots[area].configured || mapPlayerAppliedArea != area))) {
        depthSnapshot.store({}, std::memory_order_release);
        return true;
    }
    const int depth = area == 20 ? 1 : zoneSlots[area].depth;
    if (depth < 1 || depth > 99) {
        depthSnapshot.store({}, std::memory_order_release);
        error = "depth modifier run depth outside 1..99";
        return false;
    }
    if (depthMagic.area &&
        (depthMagic.game != game || depthMagic.playerId != player->dwUnitId ||
         depthMagic.area != area)) {
        depthSnapshot.store({}, std::memory_order_release);
        error = "prior depth modifier zone was not retired";
        return false;
    }
    DepthCoefficients coefficients{};
    if (!OwnedDepthCoefficients(player, coefficients, error)) {
        depthSnapshot.store({}, std::memory_order_release);
        return false;
    }
    const auto target = RoguelikeDepthMagic::ScaleBonuses(coefficients, depth);
    if (!ApplyDepthState(game, player, area, target, error)) {
        depthSnapshot.store({}, std::memory_order_release);
        return false;
    }
    depthSnapshot.store({player->dwUnitId, area, static_cast<unsigned>(depth),
        ReadZoneSheet(player)}, std::memory_order_release);
    return true;
}
bool PrepareZonePlayerState(void* game, UnitAny* player, bool hasMapAffixes,
    int penalty, const BYTE* module, StatList*& state,
    bool& createdResistanceState, std::string& error) {
    createdResistanceState = false;
    if (penalty && !state) {
        state = AllocateZoneResistanceState(game, player, module, error);
        if (!state) return false;
        createdResistanceState = true;
        if (!SetZoneResistancePenalty(state, penalty, error) ||
            !AttachZoneResistanceState(player, state, module, error)) {
            AppendZoneResistanceCleanupError(player, state, module, error);
            return false;
        }
    } else if (hasMapAffixes || penalty) {
        const BYTE* refresh = module + 0x30bd90;
        if (!Readable(refresh, 8)) {
            error = "stock player state refresh unavailable";
            return false;
        }
        using Refresh = void (__stdcall*)(UnitAny*);
        reinterpret_cast<Refresh>(const_cast<BYTE*>(refresh))(player);
    }
    return true;
}
bool ApplyExistingZoneResistancePenalty(UnitAny* player, StatList* state,
    int penalty, bool createdResistanceState, const BYTE* module,
    std::string& error) {
    if (!penalty || createdResistanceState) return true;
    if (!SetZoneResistancePenalty(state, penalty, error)) return false;
    using Refresh = void (__stdcall*)(UnitAny*);
    reinterpret_cast<Refresh>(
        const_cast<BYTE*>(module + 0x30bd90))(player);
    return true;
}
bool NormalizeZonePlayerAffixes(UnitAny* player, StatList* state,
    const RoguelikeAffixes::Roll& roll, std::string& error) {
    if (!ReadableStatArray(state, 256)) {
        error = "native player map-affix state is unreadable";
        return false;
    }
    for (unsigned i = 0; i < roll.statCount; ++i) {
        const auto& stat = roll.stats[i];
        if (stat.category < 1000 || stat.category >= 2000) continue;
        const int target = static_cast<int>(stat.category - 1000);
        const int observed = D2COMMON_GetStatValueFromStatList(
            state, target, static_cast<WORD>(stat.mapStat));
        const int expected = stat.value ? stat.value : 1;
        if (observed != expected) {
            error = "stock player map-affix state mismatch map stat " +
                std::to_string(stat.mapStat) + " target " +
                std::to_string(target) + ": expected " +
                std::to_string(expected) + ", layer observed " +
                std::to_string(observed) + ", zero layer " +
                std::to_string(D2COMMON_GetStatValueFromStatList(state, target, 0)) +
                ", effective " + std::to_string(
                    D2COMMON_GetUnitStat(player, target, 0)) +
                ", state count " + std::to_string(state->wStatCount1);
            if (state->wStatCount1 <= 32 &&
                Readable(state->pStat, size_t(state->wStatCount1) * sizeof(Stat)))
                for (unsigned entry = 0; entry < state->wStatCount1; ++entry) {
                    const Stat& observedStat = state->pStat[entry];
                    error += " [" + std::to_string(observedStat.wStatIndex) + ":" +
                        std::to_string(observedStat.wSubIndex) + "=" +
                        std::to_string(static_cast<int32_t>(observedStat.dwStatValue)) + "]";
                }
            return false;
        }
    }
    for (unsigned i = 0; i < roll.statCount; ++i) {
        const auto& stat = roll.stats[i];
        if (stat.category < 1000 || stat.category >= 2000) continue;
        const int target = static_cast<int>(stat.category - 1000);
        const int value = stat.value ? stat.value : 1;
        if (!D2COMMON_SetPropertyStat(
                state, target, 0, static_cast<WORD>(stat.mapStat)) ||
            !D2COMMON_SetPropertyStat(state, target, value, 0) ||
            D2COMMON_GetStatValueFromStatList(state, target, 0) != value ||
            D2COMMON_GetStatValueFromStatList(
                state, target, static_cast<WORD>(stat.mapStat))) {
            error = "native player statlist layer normalization failed";
            return false;
        }
    }
    return true;
}
bool RetireZonePlayer(void* game, UnitAny* player, int source, std::string& error) {
    if (source > 0 && source < 255 && zoneSlots[source].kind == Pending::ZoneKind::Imbue)
        RoguelikeImbuePanel::Invalidate();
    depthSnapshot.store({}, std::memory_order_release);
    if (game && player && !ValidateDepthOwner(game, player, error))
        return false;
    if (!mapPlayerAppliedArea && !depthMagic.area) return true;
    if (!game || !player || !PortalArea(player, source) ||
        (mapPlayerAppliedArea &&
         (mapMonsterGame != game || mapPlayerAppliedArea != source))) {
        error = "prior zone player-affix owner changed"; return false;
    }
    if (!RetireDepthMagic(game, player, source, error)) return false;
    StatList* state = D2COMMON_GetStateStatList(player, 0xc6);
    if (state) {
        const BYTE* module = reinterpret_cast<const BYTE*>(GetModuleHandleA("ProjectDiablo.dll"));
        if (!ReleaseZoneResistanceState(player, state, module, error)) return false;
    } else if (D2COMMON_GetUnitState(player, 0xc6)) {
        error = "zone player state flag exists without its stat list";
        return false;
    }
    mapPlayerAppliedArea = 0;
    return true;
}
bool ApplyZonePlayer(void* game, UnitAny* player, int area, std::string& error) {
    if (!game || !player || player->dwType != UNIT_PLAYER ||
        area < 13 || area > 254 || !PortalArea(player, area) ||
        !zoneSlots[area].configured || mapMonsterGame != game ||
        mapMonsterEpoch != zoneEpoch ||
        *reinterpret_cast<WORD*>(static_cast<BYTE*>(game) + 0x25fa) != mapPlayerCount ||
        memcmp(static_cast<BYTE*>(game) + 0x21fa, mapPlayerBytes.data(),
            size_t(mapPlayerCount) * 8)) {
        error = "selected player-affix context changed";
        return false;
    }
    if (mapPlayerAppliedArea == area) return true;
    if (mapPlayerAppliedArea) {
        error = "previous zone player state was not retired";
        return false;
    }
    const int penalty = RoguelikeResistance::AdditionalPenalty(
        zoneSlots[area].depth, D2CLIENT_GetDifficulty());
    if (!mapPlayerCount && !penalty) {
        mapPlayerAppliedArea = area;
        return true;
    }
    const BYTE* module =
        reinterpret_cast<const BYTE*>(GetModuleHandleA("ProjectDiablo.dll"));
    if (!module) {
        error = "pinned native player-state module unavailable";
        return false;
    }
    StatList* state = D2COMMON_GetStateStatList(player, 0xc6);
    if (mapPlayerCount) {
        mapPlayerBeforeMagicFind = D2COMMON_GetUnitStat(player, 80, 0);
        if (!state) {
            const BYTE* entry = module + 0x38aa70;
            const BYTE signature[] = {0x55,0x8b,0xec,0x6a,0xff};
            if (!Readable(entry, sizeof(signature)) ||
                memcmp(entry, signature, sizeof(signature))) {
                error = "stock map player applicator changed";
                return false;
            }
            using MapPlayer = int (__fastcall*)(void*, UnitAny*, void*, int);
            const int attached = reinterpret_cast<MapPlayer>(
                const_cast<BYTE*>(entry))(
                    game, player, static_cast<BYTE*>(game) + 0x21fa, area);
            if (!attached) {
                error = "stock player map-affix state was not attached";
                return false;
            }
            state = D2COMMON_GetStateStatList(player, 0xc6);
        }
        if (!state) {
            error = "native player state absent after map entry";
            return false;
        }
        if (!NormalizeZonePlayerAffixes(
                player, state, zoneSlots[area].affixes, error)) return false;
    }
    bool createdResistanceState = false;
    if (!PrepareZonePlayerState(game, player, mapPlayerCount != 0, penalty,
            module, state, createdResistanceState, error)) return false;
    if (mapPlayerCount) {
        mapPlayerAfterMagicFind = D2COMMON_GetUnitStat(player, 80, 0);
        if (zoneSlots[area].affixes.magicFind > 0 &&
            mapPlayerAfterMagicFind - mapPlayerBeforeMagicFind <
                zoneSlots[area].affixes.magicFind) {
            error = "native map-player magic find did not affect item-quality stat";
            return false;
        }
    }
    if (!ApplyExistingZoneResistancePenalty(player, state, penalty,
            createdResistanceState, module, error)) return false;
    mapPlayerAppliedArea = area;
    return true;
}
bool ValidOrdinaryDensity(const Pending::Zone& zone) {
    if (zone.density <= 0) return false;
    if (!zone.depth || zone.testOnly) return true;
    return zone.densityBaseline > 0 && zone.densityBaseline <= 100000 &&
        zone.density == RoguelikeAffixes::NativeDensity(
            zone.densityBaseline, zone.affixes.densityPercent);
}
json ConfigureZone(void* game, UnitAny* player, const Pending& request,
    bool* startedWrite = nullptr) {
    const Pending::Zone& zone = *request.zoneJob;
    if (!ObservationTelemetry::MatchesContext(request.expectedEpoch, game, player))
        return {{"ok", false}, {"code", "stale_epoch"}, {"request_id", request.id}};
    if (!game || !player || player->dwType != UNIT_PLAYER || player->dwUnitId != request.playerId ||
        !player->pPath || !player->pPath->pRoom1 || !player->pPath->pRoom1->pRoom2 ||
        !player->pPath->pRoom1->pRoom2->pLevel)
        return Failure("wrong source area for cave configuration");
    const DWORD source = player->pPath->pRoom1->pRoom2->pLevel->dwLevelNo;
    if ((source != 1 && source != 20 && !IsRunArenaLevel(source)) || source == zone.level)
        return Failure("wrong source area for cave configuration");
    if (!TargetAvailable(player, zone.level))
        return TargetFailure(player, zone.level, request.id);
    const RoguelikeSummitGeometry::EncounterPreset* smallPreset = nullptr;
    if (SummitEvent(zone.kind) &&
        !ServerSpawns::EventMapBound(zone.level, zone.kind, zone.legacySummit, nullptr, &smallPreset))
        return Failure("event destination does not match its authenticated preset and dimensions");
    if (UberArena(zone.level) && (!BossZone(zone.kind) ||
        !RoguelikeUber::Destination(zone.level, zone.classId) ||
        !RoguelikeUber::ValidTier(zone.classId, zone.uberTier) || zone.bossFormation.Extras()))
        return Failure("invalid stock Uber destination");
    if (zone.level >= 138 || UberArena(zone.level)) {
        std::string error;
        if (!InstallArenaActLookup(error))
            return Failure("scoped arena act lookup unavailable: " + error);
    }
    std::string imageError;
    if (!VerifiedPortalEntry(imageError) ||
        (UberArena(zone.level) && !LabProfile::VerifyMod(imageError))) return Failure(imageError);
    sgptDataTable* table = Tables();
    if (!table || !table->pLevelsTxt || table->dwLevelsRecs < 255 ||
        table->dwLevelsRecs > 1024 ||
        !Readable(table->pLevelsTxt, size_t(table->dwLevelsRecs) * sizeof(LevelsTxt)) ||
        !table->pMonStatsTxt || !table->dwMonStatsRecs || table->dwMonStatsRecs > 32768 ||
        !Readable(table->pMonStatsTxt, size_t(table->dwMonStatsRecs) * sizeof(MonStatsTxt)) ||
        static_cast<DWORD>(zone.classId) >= table->dwMonStatsRecs)
        return Failure("unrecognized loaded S14 level or monster table");
    const MonStatsTxt& monster = table->pMonStatsTxt[zone.classId];
    const bool ordinary = zone.kind == Pending::ZoneKind::Monster;
    const bool boss = BossZone(zone.kind);
    if (ordinary) {
        if (!zone.monsterClassCount ||
            zone.monsterClassCount > zone.monsterClasses.size() ||
            zone.monsterClasses[0] != zone.classId)
            return Failure("selected monster roster is empty, oversized or has a different primary class");
        for (unsigned index = 0; index < zone.monsterClassCount; ++index) {
            const int classId = zone.monsterClasses[index];
            if (classId < 0 ||
                static_cast<DWORD>(classId) >= table->dwMonStatsRecs ||
                !Readable(table->pMonStatsTxt + classId, sizeof(MonStatsTxt)))
                return Failure("selected monster roster contains an invalid class");
            const MonStatsTxt& candidate = table->pMonStatsTxt[classId];
            if (!candidate.dwFlags.bEnabled || !candidate.dwFlags.bKillable ||
                candidate.dwFlags.bNPC || candidate.dwFlags.binTown)
                return Failure("selected monster roster contains a non-hostile class");
            for (unsigned previous = 0; previous < index; ++previous)
                if (zone.monsterClasses[previous] == classId)
                    return Failure("selected monster roster contains a duplicate class");
        }
    }
    RoguelikeAffixes::Roll mapAffixes = zone.affixes;
    if (boss && !RoguelikeAffixes::EnsureWarlordBossCorruption(mapAffixes))
        return Failure("native boss-corruption zone affix is invalid");
    if (ordinary && (!monster.dwFlags.bEnabled ||
        !monster.dwFlags.bKillable || monster.dwFlags.bNPC ||
        monster.dwFlags.binTown || !ValidOrdinaryDensity(zone)))
        return Failure("selected monster is not a natural hostile class");
    if (!ordinary && (zone.density != 0 || zone.densityBaseline != 0 ||
        zone.monsterClassCount != 0 ||
        (boss && zone.bossSuperuniqueId < -1) ||
        (!boss && zone.bossSuperuniqueId != -1) ||
        (!boss && zone.classId != 5)))
        return Failure("event zone roster or boss identity changed");
    if (boss && (!monster.dwFlags.bEnabled || !monster.dwFlags.bKillable ||
        monster.dwFlags.bNPC || monster.dwFlags.binTown ||
        (zone.bossSuperuniqueId >= 0 &&
         (table->dwSuperUniquesRecs > 32768 ||
          static_cast<DWORD>(zone.bossSuperuniqueId) >= table->dwSuperUniquesRecs))))
        return Failure("selected boss record is no longer spawnable");
    if (zoneEpoch != request.expectedEpoch) {
        std::string error;
        if (!ResetZoneRows(error, game, request.expectedEpoch)) return Failure(error);
        zoneRows = table->pLevelsTxt;
        zoneEpoch = request.expectedEpoch;
        zoneGame = game;
    }
    if (zoneGame != game || zoneRows != table->pLevelsTxt)
        return Failure("game or level table changed during cave configuration");
    ZoneSlot& slot = zoneSlots[zone.level];
    const bool reuse = ReusableArena(zone.level);
    LevelsTxt& row = zoneRows[zone.level];
    if (slot.configured && (!reuse || slot.preset != EventMap(zone) ||
            memcmp(&row, &slot.configuredRow, sizeof(row))))
        return Failure("cave already configured or incompatible with retained terrain");
    const LevelsTxt& baseline = reuse ? slot.original : row;
    if (!ArenaBaseline(baseline, zone.level, table->dwMonStatsRecs))
        return {{"ok", false}, {"code", "malformed_level_table"},
            {"request_id", request.id}, {"to_level", zone.level},
            {"row_level", row.wLevelNo}, {"normal_level", row.wMonLvl[0]},
            {"expansion_level", row.wMonLvlEx[0]}, {"num_mon", row.dwNumMon},
            {"density", {row.dwMonDen[0], row.dwMonDen[1], row.dwMonDen[2]}}};
    // Level TXT writes do not change the already-constructed MonsterRegion.
    // S13 MonsterRegion.cpp RVA CAB30 indexes this game-owned cache by level
    // at game+0xF0; its density at +0x2B8 drives natural room population.
    const auto* regions = reinterpret_cast<void* const*>(
        reinterpret_cast<const BYTE*>(game) + 0xF0);
    if (!Readable(regions + zone.level, sizeof(void*)))
        return Failure("unrecognized server monster region index");
    auto* region = reinterpret_cast<BYTE*>(regions[zone.level]);
    if (!region || !Readable(region, 0x2E4) ||
        *reinterpret_cast<const DWORD*>(region + 0x2C0) != static_cast<DWORD>(zone.level) ||
        *reinterpret_cast<const DWORD*>(region + 0x2B8) != (reuse ? slot.regionDensity : row.dwMonDen[0]))
        return Failure("natural monster region absent or baseline density changed");
    const DWORD originalDensity = *reinterpret_cast<DWORD*>(region + 0x2B8);
    const int originalLevel = *reinterpret_cast<int*>(region + 0x2dc);
    const int originalBaseLevel = *reinterpret_cast<int*>(region + 0x2e0);
    LevelsTxt replacement = baseline;
    // Arena scenery must not inherit the campaign quest of its source map.
    replacement.nQuest = 0;
    TownBinding town;
    const auto* preset = EventMap(zone);
    if (!preset && zone.kind == Pending::ZoneKind::Merchant) return Failure("missing Market act");
    if (preset) {
        if (!TownPaletteLoader() || (!reuse && !PrepareEventMap(*table, zone.level, *preset, town)))
            return Failure("installed event preset or palette unavailable");
        const auto& sourceRow = table->pLevelsTxt[preset->level];
        if (sourceRow.nPal > 4) return Failure("invalid event palette");
        replacement.nPal = sourceRow.nPal;
        replacement.nIsInside = sourceRow.nIsInside;
        replacement.nWaypoint = 255;
        replacement.dwThemes = 0;
        memset(replacement.nObjGroup, 0, sizeof(replacement.nObjGroup));
        memset(replacement.nObjPrb, 0, sizeof(replacement.nObjPrb));
    }
    replacement.dwNumMon = ordinary && !zone.resumeCleared ?
        zone.monsterClassCount * 0x01010101 : 0;
    for (unsigned difficulty = 0; difficulty < 3; ++difficulty) {
        replacement.wMonLvl[difficulty] = static_cast<WORD>(zone.monsterLevel);
        replacement.wMonLvlEx[difficulty] = static_cast<WORD>(zone.monsterLevel);
        replacement.dwMonDen[difficulty] = zone.resumeCleared ? 0 : zone.density;
    }
    for (unsigned index = 0; index < 25; ++index) {
        replacement.wMon[index] = 0;
        replacement.wNMon[index] = 0;
        replacement.wUMon[index] = 0;
    }
    if (ordinary && !zone.resumeCleared) {
        for (unsigned index = 0; index < zone.monsterClassCount; ++index) {
            const WORD classId = static_cast<WORD>(zone.monsterClasses[index]);
            replacement.wMon[index] = classId;
            replacement.wNMon[index] = classId;
            replacement.wUMon[index] = classId;
        }
    }
    if (zone.kind == Pending::ZoneKind::Forge)
        wcscpy_s(replacement.wszLevelName, RoguelikePortalLabels::ForgeZoneName);
    const int absoluteDepth = zone.absoluteDepth ? zone.absoluteDepth : zone.depth;
    if (zone.kind != Pending::ZoneKind::Forge && absoluteDepth > 0 &&
        wcscmp(baseline.wszLevelName, L"The Abyss") == 0)
        swprintf_s(replacement.wszLevelName, L"The Abyss - Level %d", absoluteDepth);
    if (startedWrite) *startedWrite = true;
    if (!reuse) slot.original = row;
    const LevelsTxt& previous = reuse ? slot.configuredRow : slot.original;
    if (!UpdateLevelRow(row, replacement)) {
        UpdateLevelRow(row, previous);
        return Failure("cannot write loaded level TXT row safely");
    }
    std::string hookError;
    // A resumed boss or event may precede the first populated cave. Install
    // the constructor hook there too, without enabling roster replacement.
    if (CombatZone(zone.kind) && !zone.resumeCleared &&
        !ServerMonsters::EnableNaturalZone(game, request.expectedEpoch, zone.level,
            zone.monsterClasses, ordinary ? zone.monsterClassCount : 0,
            zone.monsterLevel, hookError)) {
        if (!UpdateLevelRow(row, previous))
            return Failure("natural hook rejected and level row restoration is uncertain: " + hookError);
        return Failure("natural constructor hook rejected: " + hookError);
    }
    // The loaded level row controls natural room creation; the already-built
    // MonsterRegion receives the native map-world density and area-level roll.
    // Automated choices apply stock density affixes to the highest eligible
    // vanilla area density. Explicit/test zones keep their absolute density.
    // Suppress both native population sources, including map-added packs.
    if (zone.resumeCleared) mapAffixes = {};
    const int baselineDensity = zone.resumeCleared ? 0 :
        ordinary && zone.depth && !zone.testOnly ?
            zone.densityBaseline : zone.density;
    *reinterpret_cast<DWORD*>(region + 0x2B8) = baselineDensity;
    *reinterpret_cast<int*>(region + 0x2dc) = zone.monsterLevel;
    *reinterpret_cast<int*>(region + 0x2e0) =
        zone.monsterLevel - mapAffixes.areaLevel;
    if (!ApplyMapContext(game, request.expectedEpoch, zone.level,
            mapAffixes, replacement.dwMonDen[0], zone.monsterLevel, baselineDensity, imageError)) {
        *reinterpret_cast<DWORD*>(region + 0x2B8) = originalDensity;
        *reinterpret_cast<int*>(region + 0x2dc) = originalLevel;
        *reinterpret_cast<int*>(region + 0x2e0) = originalBaseLevel;
        if (!UpdateLevelRow(row, previous))
            return Failure("native map context rejected and row restoration is uncertain: " + imageError);
        return Failure("native map context rejected: " + imageError);
    }
    if (reuse) {
        const auto original = slot.original;
        const int firstLevel = slot.originalRegionLevel;
        const int firstBaseLevel = slot.originalRegionBaseLevel;
        if (!slot.retiredPresetRooms.empty()) {
            TargetStatus existing;
            TargetUnused(runPlayer, zone.level, &existing);
            if (!existing.generated) slot.retiredPresetRooms.clear();
        }
        auto retiredRooms = std::move(slot.retiredPresetRooms);
        slot = {};
        slot.retiredPresetRooms = std::move(retiredRooms);
        slot.original = original;
        slot.originalRegionLevel = firstLevel;
        slot.originalRegionBaseLevel = firstBaseLevel;
        slot.reusable = true; // Consumed only when the transfer commits.
        slot.recycledCombat = ordinary && !zone.resumeCleared;
        slot.replayUberPresets = UberArena(zone.level) && !zone.resumeCleared;
    } else {
        slot.originalRegionLevel = originalLevel;
        slot.originalRegionBaseLevel = originalBaseLevel;
    }
    if (preset && !reuse) {
        townBindings.push_back(town);
        SetTownRows(town, true);
    }
    slot.preset = preset;
    slot.smallPreset = preset ? nullptr : smallPreset;
    slot.townAct = preset ? replacement.nPal + 1 : 0;
    slot.magicFind = zone.magicFind;
    slot.depth = zone.depth;
    slot.absoluteDepth = absoluteDepth;
    slot.densityBaseline = zone.densityBaseline;
    slot.testOnly = zone.testOnly;
    slot.encounter = zone.encounter;
    slot.invaders = nullptr;
    slot.fortifiedPack = nullptr;
    slot.legacySummit = zone.legacySummit;
    slot.merchantRoleOverride = zone.merchantRoleOverride;
    slot.merchantRoleClasses = zone.merchantRoleClasses;
    slot.essenceOffer = {};
    slot.essenceOffer.stocked = zone.essenceStocked;
    slot.uberOffer = {0, 0, zone.uberSold};
    slot.gheedSold = zone.gheedSold;
    slot.bossEssence = nullptr;
    slot.affixes = zone.resumeCleared ? zone.affixes : mapAffixes;
    slot.kind = zone.kind;
    slot.forgeEffects = zone.forgeEffects;
    slot.forgeObjectIds = zone.forgeObjectIds;
    slot.forgeCount = zone.forgeCount;
    slot.forgeSelection = zone.forgeSelection;
    slot.forgeTokenDropped = zone.forgeTokenDropped;
    slot.forgeTokenId = zone.forgeTokenId;
    slot.armoryRemaining = zone.armoryRemaining;
    slot.imbueSpent = zone.imbueSpent;
    slot.malusGuardDead = zone.malusGuardDead;
    slot.malusClaimed = zone.malusClaimed;
    slot.fallenCount = zone.fallenCount;
    slot.fallenHalfMask = zone.fallenHalfMask;
    slot.fallenKilledMask = zone.fallenKilledMask;
    slot.urnOpened = zone.urnOpened;
    slot.urnClearedMask = zone.urnClearedMask;
    slot.regionDensity = *reinterpret_cast<const DWORD*>(region + 0x2B8);
    slot.otherShrine = zone.otherShrine;
    slot.secondOtherShrine = zone.secondOtherShrine;
    slot.bossSuperuniqueId = zone.bossSuperuniqueId;
    slot.bossFormation = zone.bossFormation;
    slot.uberTier = zone.uberTier;
    slot.suppressUberPresets = UberArena(zone.level) && zone.resumeCleared;
    slot.selectedClassId = zone.classId;
    slot.bossDeathLootPaid = zone.bossDeathLootPaid;
    slot.bossRewardsPaid = zone.bossRewardsPaid;
    slot.lootScaleBP = zone.lootScaleBP;
    slot.replayCombat = zone.replayCombat;
    slot.selectedMonsterClasses = zone.monsterClasses;
    slot.selectedMonsterClassCount = zone.monsterClassCount;
    slot.reward = zone.reward;
    slot.configuredRow = replacement;
    slot.rolledDensity = zone.density;
    slot.configured = true;
    json selectedMonsterClasses = json::array();
    for (unsigned index = 0; index < zone.monsterClassCount; ++index)
        selectedMonsterClasses.push_back(zone.monsterClasses[index]);
    mapMonsterSampleUnit = 0;
    mapMonsterSampleArea = 0;
    mapMonsterSampleBefore = 0;
    mapMonsterSampleAfter = 0;
    return {{"ok", true}, {"status", "configured"}, {"request_id", request.id},
        {"source", "offline_server"}, {"to_level", zone.level},
        {"monster_class", zone.classId}, {"monster_level", zone.monsterLevel},
        {"monster_classes", std::move(selectedMonsterClasses)},
        {"density", zone.density}, {"region_density", *reinterpret_cast<DWORD*>(region + 0x2B8)},
        {"density_baseline", baselineDensity},
        {"natural_level_hook", ordinary}, {"hp_scaling", "proportional_level_ratio"},
        {"magic_find", zone.magicFind}, {"run_level", absoluteDepth ? json(absoluteDepth) : json(nullptr)},
        {"zone_kind", static_cast<int>(zone.kind)},
        {"reward_focus", static_cast<int>(zone.reward)},
        {"zone_affixes", zone.depth ? ZoneAffixReceipt(zone.affixes) : json(nullptr)}};
}
bool RunTileClearance(const CollMap* map, int x, int y) {
    if (x < 1 || y < 1 || x >= UINT16_MAX || y >= UINT16_MAX) return false;
    for (int oy = -1; oy <= 1; ++oy) for (int ox = -1; ox <= 1; ++ox) {
        const int64_t mx = int64_t(x) + ox - map->dwPosGameX;
        const int64_t my = int64_t(y) + oy - map->dwPosGameY;
        if (mx < 0 || my < 0 || mx >= map->dwSizeGameX || my >= map->dwSizeGameY ||
            (map->pMapStart[size_t(my) * map->dwSizeGameX + size_t(mx)] & 0x3E01))
            return false;
    }
    return true;
}
template<typename Visitor>
bool VisitRunOccupants(Room1* room, Visitor visit) {
    UnitAny* unit = room->pUnitFirst;
    unsigned visited = 0;
    for (; unit && visited < 4096; unit = unit->pRoomNext, ++visited) {
        if (!Readable(unit, sizeof(UnitAny))) return false;
        if (unit->dwType == UNIT_MONSTER &&
            (unit->dwMode == NPC_MODE_DEATH || unit->dwMode == NPC_MODE_DEAD))
            continue;
        int ux, uy;
        if (unit->dwType == UNIT_ITEM) {
            if (!Readable(unit->pItemPath, sizeof(ItemPath))) return false;
            ux = unit->pItemPath->dwPosX; uy = unit->pItemPath->dwPosY;
        } else if (unit->dwType == UNIT_OBJECT) {
            if (!Readable(unit->pObjectPath, sizeof(ObjectPath))) return false;
            ux = unit->pObjectPath->dwPosX; uy = unit->pObjectPath->dwPosY;
        } else {
            if (!Readable(unit->pPath, sizeof(Path))) return false;
            ux = unit->pPath->xPos; uy = unit->pPath->yPos;
        }
        if (!visit(ux, uy)) return false;
    }
    return visited < 4096;
}
bool RunTileFree(Room1* room, const CollMap* map, int x, int y) {
    return RunTileClearance(map, x, y) && VisitRunOccupants(room, [=](int ux, int uy) {
        return std::abs(x - ux) > 2 || std::abs(y - uy) > 2;
    });
}
// Plan against one game-thread snapshot, not one native unit walk per tile.
// Construction still rechecks occupancy using RunTileFree at the chosen sites.
bool MarkRunOccupancy(Room1* room, const CollMap* map, std::vector<BYTE>& occupied) {
    return VisitRunOccupants(room, [&](int x, int y) {
        const int64_t mx = int64_t(x) - map->dwPosGameX;
        const int64_t my = int64_t(y) - map->dwPosGameY;
        for (int dy = -2; dy <= 2; ++dy) for (int dx = -2; dx <= 2; ++dx) {
            if (mx + dx >= 0 && my + dy >= 0 && mx + dx < map->dwSizeGameX &&
                    my + dy < map->dwSizeGameY)
                occupied[size_t(my + dy) * map->dwSizeGameX + size_t(mx + dx)] = 1;
        }
        return true;
    });
}
bool RunCandidateFree(const CollMap* map, const std::vector<BYTE>& occupied, int x, int y) {
    return RunTileClearance(map, x, y) &&
        !occupied[size_t(y - map->dwPosGameY) * map->dwSizeGameX + size_t(x - map->dwPosGameX)];
}
bool FindPortalTile(Room1* room, UnitAny* player, int& x, int& y) {
    if (!Readable(room->Coll, sizeof(CollMap))) return false;
    const CollMap* map = room->Coll;
    const uint64_t cells = uint64_t(map->dwSizeGameX) * map->dwSizeGameY;
    if (!cells || cells > 65536 ||
        !Readable(map->pMapStart, static_cast<size_t>(cells) * sizeof(WORD)))
        return false;
    const int px = player->pPath->xPos, py = player->pPath->yPos;
    for (int radius = 3; radius <= 16; ++radius) {
        for (int dy = -radius; dy <= radius; ++dy) {
            for (int dx = -radius; dx <= radius; ++dx) {
                if (std::abs(dx) != radius && std::abs(dy) != radius) continue;
                if (RunTileFree(room, map, px + dx, py + dy)) {
                    x = px + dx; y = py + dy; return true;
                }
            }
        }
    }
    return false;
}
bool RunFloorOpen(const CollMap* map, int x, int y, const RunTile& entry) {
    const int64_t mx = int64_t(x) - map->dwPosGameX;
    const int64_t my = int64_t(y) - map->dwPosGameY;
    if (mx < 0 || my < 0 || mx >= map->dwSizeGameX ||
        my >= map->dwSizeGameY) return false;
    const WORD flags = map->pMapStart[size_t(my) * map->dwSizeGameX + size_t(mx)];
    WORD blockers = flags & 0x1C09; // D2Common COLLIDE_MASK_PLAYER_PATH
    // D2 stamps the live player's own tile NO_PATH (0x1000). Only the
    // observed entry center can ignore that stamp; never clear actual walls.
    if (x == entry.x && y == entry.y && (flags & 0x80))
        blockers &= ~WORD(0x1000);
    return !blockers;
}
int RunTileDistance(const RunTile& a, const RunTile& b) {
    return (std::max)(std::abs(a.x - b.x), std::abs(a.y - b.y));
}
bool WalkRunFloor(const CollMap* map, const RunTile& entry,
    const RunLayout* obstacles, std::vector<BYTE>& reachable,
    std::vector<size_t>& queue) {
    const auto blocked = [&](int x, int y) {
        if (!obstacles) return false;
        const RunTile tile{x, y};
        for (unsigned i = 0; i < obstacles->actorCount; ++i)
            if (RunTileDistance(tile, obstacles->actors[i]) <= 1) return true;
        for (const RunTile& portal : obstacles->portals)
            if (portal.x && RunTileDistance(tile, portal) <= 1) return true;
        return false;
    };
    if (!RunFloorOpen(map, entry.x, entry.y, entry) || blocked(entry.x, entry.y))
        return false;
    const size_t width = map->dwSizeGameX;
    const size_t start = size_t(entry.y - map->dwPosGameY) * width +
        size_t(entry.x - map->dwPosGameX);
    reachable[start] = 1;
    queue.push_back(start);
    for (size_t head = 0; head < queue.size(); ++head) {
        const size_t current = queue[head];
        const int x = map->dwPosGameX + int(current % width);
        const int y = map->dwPosGameY + int(current / width);
        for (const RunTile delta : {RunTile{1, 0}, RunTile{-1, 0},
                                    RunTile{0, 1}, RunTile{0, -1}}) {
            const int nx = x + delta.x, ny = y + delta.y;
            if (!RunFloorOpen(map, nx, ny, entry) || blocked(nx, ny)) continue;
            const size_t offset = size_t(ny - map->dwPosGameY) * width +
                size_t(nx - map->dwPosGameX);
            if (reachable[offset]) continue;
            reachable[offset] = 1;
            queue.push_back(offset);
        }
    }
    return true;
}
bool RunLayoutAccessible(const CollMap* map, const RunTile& entry,
    const RunLayout& layout, std::vector<BYTE>& reachable,
    std::vector<size_t>& queue) {
    std::fill(reachable.begin(), reachable.end(), 0);
    queue.clear();
    if (!WalkRunFloor(map, entry, &layout, reachable, queue)) return false;
    const auto approach = [&](const RunTile& tile) {
        for (int dy = -2; dy <= 2; ++dy) for (int dx = -2; dx <= 2; ++dx) {
            const int64_t mx = int64_t(tile.x) + dx - map->dwPosGameX;
            const int64_t my = int64_t(tile.y) + dy - map->dwPosGameY;
            if (mx < 0 || my < 0 || mx >= map->dwSizeGameX ||
                my >= map->dwSizeGameY) continue;
            if (reachable[size_t(my) * map->dwSizeGameX + size_t(mx)])
                return true;
        }
        return false;
    };
    for (unsigned i = 0; i < layout.actorCount; ++i)
        if (!approach(layout.actors[i])) return false;
    for (const RunTile& portal : layout.portals)
        if (portal.x && !approach(portal)) return false;
    return true;
}
bool ChestTileHasApproachSpace(const CollMap* map,
    const std::vector<BYTE>& occupied, const RunTile& tile) {
    unsigned openApproaches = 0;
    for (int dy = -1; dy <= 1; ++dy)
        for (int dx = -1; dx <= 1; ++dx) {
            if (!dx && !dy) continue;
            if (RunCandidateFree(map, occupied, tile.x + dx, tile.y + dy) &&
                ++openApproaches >= 4)
                return true;
        }
    return false;
}
// Opposite diagonals project to two separate rows on screen. Narrow
// boardwalks can instead use the collision-driven layout below.
bool TryMarketRows(const CollMap* map, const std::vector<BYTE>& occupied,
    const RunTile& entry, RunLayout& layout, std::vector<BYTE>& reachable,
    std::vector<size_t>& queue) {
    const int x = entry.x, y = entry.y;
    RunLayout rows{};
    rows.portalRoom = layout.portalRoom;
    rows.actorCount = 4;
    rows.actors = {{{x - 8, y + 3}, {x - 4, y - 2}, {x, y - 6}, {x + 4, y - 9}}};
    rows.portals = {{{x - 3, y + 8}, {x + 4, y + 4}, {x + 8, y - 3}}};
    for (unsigned i = 0; i < rows.actorCount; ++i)
        if (!RunCandidateFree(map, occupied, rows.actors[i].x, rows.actors[i].y)) return false;
    for (const auto& tile : rows.portals)
        if (!RunCandidateFree(map, occupied, tile.x, tile.y)) return false;
    if (!RunLayoutAccessible(map, entry, rows, reachable, queue)) return false;
    layout = rows;
    return true;
}
// Five tiles between portal centers leave their 3x3 footprints and
// approach lanes separate. Prefer a compact triangle before the line fallback.
template <typename Choose, typename Accept>
bool TryCompactPortals(const CollMap* map, const std::vector<BYTE>& occupied,
    const RunTile& entry, const RunTile& center, bool playerSouth,
    RunLayout& layout, std::vector<BYTE>& reachable, std::vector<size_t>& queue,
    const Choose& choose, const Accept& accept) {
    // Cleared rooms have no event actors to frame. Keep exits by the
    // player, rotating the triangle to fit narrow wings of the Cloister.
    const int searchRadius = layout.actorCount ? 4 : 9;
    for (int radius = 0; radius <= searchRadius; ++radius) {
        for (int dy = -radius; dy <= radius; ++dy) {
            for (int dx = -radius; dx <= radius; ++dx) {
                if ((std::max)(std::abs(dx), std::abs(dy)) != radius) continue;
                for (int turn = 0; turn < (layout.actorCount ? 2 : 4); ++turn) {
                    const int facing = playerSouth != bool(turn % 2) ? 1 : -1;
                    const int x = center.x + dx, y = center.y + dy;
                    const auto point = [&](int along, int across) -> RunTile {
                        if (turn < 2) return {x + along, y + across * facing};
                        return {x + across * facing, y + along};
                    };
                    const std::array<RunTile, 3> triangle{{
                        point(-5, 2), point(0, -3), point(5, 2),
                    }};
                    bool free = true;
                    for (const RunTile& tile : triangle) {
                        if (!RunCandidateFree(map, occupied, tile.x, tile.y)) {
                            free = false;
                            break;
                        }
                    }
                    if (!free) continue;
                    layout.portals = triangle;
                    layout.actors = {};
                    bool actorsFit = true;
                    for (unsigned i = 0; i < layout.actorCount; ++i)
                        if (!choose(i, layout.actorCount, false, layout.actors[i])) {
                            actorsFit = false;
                            break;
                        }
                    if (actorsFit && accept() &&
                        RunLayoutAccessible(map, entry, layout, reachable, queue))
                        return true;
                }
            }
        }
    }
    return false;
}
// One collision component and one plan for the whole event, rather than
// placing each sprite at the first free tile three steps from the player.
bool PlanRunLayoutFrom(Room1* room, const RunTile& entry, unsigned actorCount,
    RunLayout& layout, bool safeChestActors, bool forgeActors = false) {
    if (!room || !Readable(room->Coll, sizeof(CollMap)) ||
        actorCount > layout.actors.size()) return false;
    layout = {};
    const CollMap* map = room->Coll;
    const uint64_t cells = uint64_t(map->dwSizeGameX) * map->dwSizeGameY;
    if (!cells || cells > 65536 ||
        !Readable(map->pMapStart, size_t(cells) * sizeof(WORD))) return false;
    layout.portalRoom = room;
    std::vector<BYTE> reachable(size_t(cells), 0);
    std::vector<size_t> queue;
    queue.reserve(size_t(cells));
    if (!WalkRunFloor(map, entry, nullptr, reachable, queue)) return false;
    std::vector<BYTE> occupied(size_t(cells), 0);
    if (!MarkRunOccupancy(room, map, occupied)) return false;
    std::vector<RunTile> candidates;
    candidates.reserve(queue.size());
    int minX = INT_MAX, minY = INT_MAX, maxX = 0, maxY = 0;
    for (const size_t cell : queue) {
        const int x = map->dwPosGameX + int(cell % map->dwSizeGameX);
        const int y = map->dwPosGameY + int(cell / map->dwSizeGameX);
        // Keep the whole event in its courtyard or chamber, even when
        // the same Room1 also spans a distant corridor or another hall.
        if ((actorCount == 4 || safeChestActors) &&
            (std::abs(x - entry.x) > 12 || std::abs(y - entry.y) > 12))
            continue;
        if (!RunCandidateFree(map, occupied, x, y)) continue;
        candidates.push_back({x, y});
        minX = (std::min)(minX, x); maxX = (std::max)(maxX, x);
        minY = (std::min)(minY, y); maxY = (std::max)(maxY, y);
    }
    if (candidates.size() < actorCount + layout.portals.size()) return false;
    if (actorCount && (maxX - minX < 12 || maxY - minY < 10)) return false;
    if (actorCount == 4 && TryMarketRows(map, occupied, entry, layout, reachable, queue))
        return true;
    layout.actorCount = actorCount;
    const bool playerSouth = entry.y >= minY + (maxY - minY) / 2;
    const bool sanctuary = actorCount == 7;
    const int actorY = minY + (maxY - minY) *
        (forgeActors || sanctuary ? 2 : (playerSouth ? 1 : 3)) / 4;
    const int portalY = minY + (maxY - minY) * (playerSouth ? 3 : 1) / 4;
    const auto choose = [&](unsigned index, unsigned count, bool portal,
                            RunTile& output) {
        const bool sanctuaryActor = !portal && sanctuary;
        static constexpr RunTile sanctuaryOffsets[] = {
            {2, 0}, {-2, 0}, {0, -7}, {7, -2}, {4, 6}, {-4, 6}, {-7, -2}
        };
        const int centerX = minX + (maxX - minX) / 2;
        const int anchorX = sanctuaryActor ? centerX + sanctuaryOffsets[index].x :
            count == 1 ? centerX : minX + (maxX - minX) * int(index) / int(count - 1);
        const int anchorY = portal ? portalY : sanctuaryActor ?
            actorY + sanctuaryOffsets[index].y * (playerSouth ? 1 : -1) : actorY;
        // Merchant feet need four tiles; the legacy line fallback retains
        // its wider seven-tile portal separation.
        const int actorSpacing = portal ? 7 : (actorCount >= 4 ? 4 : 5);
        int best = INT_MAX;
        bool found = false;
        for (const RunTile& tile : candidates) {
            // Keep tall merchant sprites off the cliff and back wall so
            // their bodies are visibly separate and easy to mouse-target.
            if (!portal && actorCount == 4 &&
                (tile.x < minX + 2 || tile.x > maxX - 2 ||
                 tile.y < minY + 3 || tile.y > maxY - 4))
                continue;
            if (!portal && safeChestActors && (!sanctuaryActor || index == 1) &&
                (!RoguelikeLoot::InsideRoomMargin(
                    tile.x, tile.y, minX, minY, maxX, maxY, 3) ||
                 !ChestTileHasApproachSpace(map, occupied, tile)))
                continue;
            bool clear = true;
            for (unsigned i = 0; i < layout.actorCount; ++i) {
                const RunTile& actor = layout.actors[i];
                if (actor.x && RunTileDistance(tile, actor) < actorSpacing)
                    { clear = false; break; }
            }
            if (!clear) continue;
            for (const RunTile& choice : layout.portals)
                if (choice.x && RunTileDistance(tile, choice) < (sanctuaryActor ? 5 : 7))
                    { clear = false; break; }
            if (!clear) continue;
            const int score = 2 * std::abs(tile.x - anchorX) +
                3 * std::abs(tile.y - anchorY);
            if (score < best) { best = score; output = tile; found = true; }
        }
        return found;
    };
    const auto surroundsCenter = [&] {
        if (!sanctuary) return true;
        for (unsigned i = 0; i < 5; ++i) {
            const RunTile a = layout.actors[2 + i];
            const RunTile b = layout.actors[2 + (i + 1) % 5];
            for (unsigned j = 0; j < 2; ++j) {
                const RunTile center = layout.actors[j];
                const int side = (b.x - a.x) * (center.y - a.y) -
                    (b.y - a.y) * (center.x - a.x);
                if (playerSouth ? side <= 0 : side >= 0) return false;
            }
        }
        return true;
    };
    const RunTile center = actorCount ? RunTile{minX + (maxX - minX) / 2, portalY} : entry;
    if (TryCompactPortals(map, occupied, entry, center, playerSouth,
            layout, reachable, queue, choose, surroundsCenter)) return true;
    if (maxX - minX < 12 || maxY - minY < 10) return false;
    layout.portals = {};
    layout.actors = {};
    // Reserve the choice side first: four merchants must not displace the
    // final vendor into the portal lane or against the front wall.
    for (unsigned i = 0; i < layout.portals.size(); ++i)
        if (!choose(i, unsigned(layout.portals.size()), true,
                    layout.portals[i])) return false;
    for (unsigned i = 0; i < actorCount; ++i)
        if (!choose(i, actorCount, false, layout.actors[i])) return false;
    return surroundsCenter() && RunLayoutAccessible(map, entry, layout, reachable, queue);
}
bool PlanRunLayout(Room1* room, UnitAny* player, unsigned actorCount,
    RunLayout& layout, bool safeChestActors = false, bool forgeActors = false) {
    return player && player->pPath && PlanRunLayoutFrom(room,
        {player->pPath->xPos, player->pPath->yPos}, actorCount, layout,
        safeChestActors, forgeActors);
}

bool ConfiguredEventMapBound(int level, const Level* live = nullptr) {
    return level >= 13 && level <= 254 && zoneSlots[level].configured &&
        ServerSpawns::EventMapBound(level, zoneSlots[level].kind, zoneSlots[level].legacySummit, live);
}
bool SummitCenter(Room1* room, int level, RunTile& center) {
    if (!Readable(room, sizeof(Room1)) ||
        !Readable(room->pRoom2, sizeof(Room2)) ||
        !Readable(room->pRoom2->pLevel, sizeof(Level)) ||
        room->pRoom2->pLevel->dwLevelNo != static_cast<DWORD>(level) ||
        !ConfiguredEventMapBound(level, room->pRoom2->pLevel)) return false;
    const Room2* metadata = room->pRoom2;
    const Level* area = metadata->pLevel;
    RoguelikeSummitGeometry::Tile authored{};
    if (!RoguelikeSummitGeometry::Center(
            area->dwPosX, area->dwPosY, area->dwSizeX, area->dwSizeY,
            metadata->dwPosX, metadata->dwPosY,
            metadata->dwSizeX, metadata->dwSizeY, authored, zoneSlots[level].preset, zoneSlots[level].smallPreset))
        return false;
    center = {authored.x, authored.y};
    return true;
}
bool SummitRoomDataBindings(std::string& error) {
    HMODULE common = GetModuleHandleA("D2Common.dll");
    const BYTE add[] = {0x8b,0x54,0x24,0x04,0x85,0xd2,0x75,0x1f};
    const BYTE remove[] = {0x8b,0x4c,0x24,0x04,0x85,0xc9,0x75,0x1f};
    const auto* base = reinterpret_cast<const BYTE*>(common);
    if (!LabProfile::VerifyCommon(error) || !base ||
        !Readable(base + 0x3cca0, sizeof(add)) ||
        !Readable(base + 0x3cbe0, sizeof(remove)) ||
        memcmp(base + 0x3cca0, add, sizeof(add)) ||
        memcmp(base + 0x3cbe0, remove, sizeof(remove)) ||
        GetProcAddress(common, MAKEINTRESOURCEA(10401)) !=
            reinterpret_cast<FARPROC>(const_cast<BYTE*>(base + 0x3cca0)) ||
        GetProcAddress(common, MAKEINTRESOURCEA(11099)) !=
            reinterpret_cast<FARPROC>(const_cast<BYTE*>(base + 0x3cbe0))) {
        error = "unsupported native room data functions";
        return false;
    }
    return true;
}
Room2* SummitRoomForTile(Level* level, int x, int y, std::string& error) {
    if (!Readable(level, sizeof(Level)) || !x || !y ||
        x < level->dwPosX || y < level->dwPosY ||
        int64_t(x) >= int64_t(level->dwPosX) + level->dwSizeX ||
        int64_t(y) >= int64_t(level->dwPosY) + level->dwSizeY) {
        error = "Summit level or tile is invalid";
        return nullptr;
    }
    Room2* found = nullptr;
    unsigned count = 0;
    for (Room2* room = level->pRoom2First; room; room = room->pRoom2Next) {
        if (++count > 512 || !Readable(room, sizeof(Room2)) ||
            room->pLevel != level || !room->dwSizeX || !room->dwSizeY) {
            error = "Summit room catalog is invalid";
            return nullptr;
        }
        const int64_t right = int64_t(room->dwPosX) + room->dwSizeX;
        const int64_t bottom = int64_t(room->dwPosY) + room->dwSizeY;
        if (x < room->dwPosX || x >= right || y < room->dwPosY || y >= bottom)
            continue;
        if (found) {
            error = "Summit tile maps to multiple Room2 records";
            return nullptr;
        }
        found = room;
    }
    if (!found) error = "Summit tile has no generated Room2";
    return found;
}
bool AcquireSummitRoom(Act* act, int level, Level* area, int tileX, int tileY,
    ZoneSlot& zone, Room1*& active, std::string& error) {
    Room2* metadata = SummitRoomForTile(area, tileX, tileY, error);
    if (!metadata || !Readable(act, sizeof(Act)) ||
        area->dwLevelNo != static_cast<DWORD>(level)) return false;
    const int roomX = metadata->dwPosX;
    const int roomY = metadata->dwPosY;
    for (unsigned index = 0; index < zone.summitRoomLeaseCount; ++index) {
        const ZoneSlot::SummitLease& lease = zone.summitRoomLeases[index];
        if (lease.room2 != metadata) continue;
        if (!lease.held || lease.releaseAttempted ||
            !Readable(metadata->pRoom1, sizeof(Room1)) ||
            metadata->pRoom1->pRoom2 != metadata) {
            error = "existing Summit room lease is uncertain";
            return false;
        }
        active = metadata->pRoom1;
        return true;
    }
    if (zone.summitRoomLeaseCount == zone.summitRoomLeases.size() ||
        !SummitRoomDataBindings(error)) return false;
    WORD* references = reinterpret_cast<WORD*>(
        reinterpret_cast<BYTE*>(metadata) + 0x0e);
    if (!Readable(references, sizeof(*references)) || *references == UINT16_MAX) {
        error = "Summit room reference count is unavailable";
        return false;
    }
    const WORD before = *references;
    if (zone.summitLeaseDiagnosticCount ==
        zone.summitLeaseDiagnostics.size()) {
        unsigned stale = 0;
        while (stale < zone.summitLeaseDiagnosticCount &&
               zone.summitLeaseDiagnostics[stale].held)
            ++stale;
        if (stale == zone.summitLeaseDiagnosticCount) {
            error = "Summit room lease diagnostic history is full";
            return false;
        }
        for (unsigned move = stale + 1;
             move < zone.summitLeaseDiagnosticCount; ++move)
            zone.summitLeaseDiagnostics[move - 1] =
                zone.summitLeaseDiagnostics[move];
        zone.summitLeaseDiagnostics[
            --zone.summitLeaseDiagnosticCount] = {};
    }
    auto& diagnostic =
        zone.summitLeaseDiagnostics[zone.summitLeaseDiagnosticCount++];
    diagnostic = {};
    diagnostic.room2 = metadata;
    diagnostic.level = static_cast<DWORD>(level);
    diagnostic.x = roomX;
    diagnostic.y = roomY;
    diagnostic.acquireBefore = before;
    diagnostic.held = true;
    D2COMMON_AddRoomData(act, level, roomX, roomY, nullptr);
    if (!Readable(references, sizeof(*references))) {
        diagnostic.uncertain = true;
        zone.summitRoomLeases[zone.summitRoomLeaseCount++] = {
            act, metadata, static_cast<DWORD>(level), roomX, roomY, true, true};
        error = "Summit room reference count became unreadable";
        return false;
    }
    const WORD after = *references;
    diagnostic.acquireAfter = after;
    diagnostic.acquireAfterKnown = true;
    if (after != static_cast<WORD>(before + 1)) {
        diagnostic.uncertain = true;
        zone.summitRoomLeases[zone.summitRoomLeaseCount++] = {
            act, metadata, static_cast<DWORD>(level), roomX, roomY, true, true};
        error = "Summit Room2 lease acquisition was not confirmed";
        return false;
    }
    diagnostic.acquireConfirmed = true;
    if (!Readable(metadata, sizeof(Room2)) || metadata->pLevel != area) {
        diagnostic.uncertain = true;
        zone.summitRoomLeases[zone.summitRoomLeaseCount++] = {
            act, metadata, static_cast<DWORD>(level), roomX, roomY, true, true};
        error = "Summit Room2 changed after acquisition";
        return false;
    }
    active = metadata->pRoom1;
    zone.summitRoomLeases[zone.summitRoomLeaseCount++] = {
        act, metadata, static_cast<DWORD>(level), roomX, roomY, true, false};
    if (!Readable(active, sizeof(Room1)) || active->pRoom2 != metadata) {
        error = "Summit Room2 did not materialize";
        return false;
    }
    return true;
}
bool ReleaseSummitRoomLeases(ZoneSlot& zone, std::string& error) {
    if (zone.summitRoomLeaseCount && !SummitRoomDataBindings(error))
        return false;
    bool complete = true;
    for (unsigned index = 0; index < zone.summitRoomLeaseCount;) {
        ZoneSlot::SummitLease& lease = zone.summitRoomLeases[index];
        ZoneSlot::SummitLeaseDiagnostic* diagnostic = nullptr;
        for (unsigned trace = zone.summitLeaseDiagnosticCount; trace > 0; --trace) {
            auto& candidate = zone.summitLeaseDiagnostics[trace - 1];
            if (candidate.room2 == lease.room2 && candidate.held) {
                diagnostic = &candidate;
                break;
            }
        }
        WORD* references = lease.room2 ? reinterpret_cast<WORD*>(
            reinterpret_cast<BYTE*>(lease.room2) + 0x0e) : nullptr;
        if (!lease.held || lease.releaseAttempted ||
            !Readable(lease.act, sizeof(Act)) ||
            !Readable(lease.room2, sizeof(Room2)) ||
            !Readable(lease.room2->pLevel, sizeof(Level)) ||
            lease.level != lease.room2->pLevel->dwLevelNo ||
            !Readable(references, sizeof(*references)) || !*references) {
            if (diagnostic) diagnostic->uncertain = true;
            error = "Summit room lease release is uncertain";
            complete = false;
            ++index;
            continue;
        }
        const WORD before = *references;
        if (diagnostic) {
            diagnostic->releaseAttempted = true;
            diagnostic->releaseBefore = before;
            diagnostic->releaseBeforeKnown = true;
        }
        lease.releaseAttempted = true;
        D2COMMON_RemoveRoomData(lease.act, static_cast<int>(lease.level),
            lease.x, lease.y, nullptr);
        const bool afterReadable = Readable(references, sizeof(*references));
        if (diagnostic && afterReadable) {
            diagnostic->releaseAfter = *references;
            diagnostic->releaseAfterKnown = true;
        }
        const bool released = afterReadable &&
            *references == static_cast<WORD>(before - 1);
        if (diagnostic) {
            diagnostic->held = !released;
            diagnostic->releaseConfirmed = released;
            diagnostic->uncertain = !released;
        }
        if (!released) {
            error = "Summit Room2 reference count did not decrement once";
            complete = false;
            ++index;
            continue;
        }
        lease.held = false;
        for (unsigned next = index + 1;
             next < zone.summitRoomLeaseCount; ++next)
            zone.summitRoomLeases[next - 1] = zone.summitRoomLeases[next];
        zone.summitRoomLeases[--zone.summitRoomLeaseCount] = {};
    }
    return complete;
}
void AppendForgeLeaseReleaseError(ZoneSlot& zone, std::string& message) {
    std::string error;
    if (!ReleaseSummitRoomLeases(zone, error)) message += "; " + error;
}
bool FindSummitLanding(Room1* room, const RunTile& center, RunTile& landing,
    const RoguelikeSummitGeometry::EncounterPreset* smallPreset = nullptr) {
    static constexpr std::array<RunTile, 9> offsets{{
        {0,0}, {0,1}, {1,0}, {-1,0}, {0,-1},
        {1,1}, {-1,1}, {1,-1}, {-1,-1}}};
    if (!Readable(room, sizeof(Room1)) || !Readable(room->Coll, sizeof(CollMap)))
        return false;
    for (const RunTile& offset : offsets) {
        const RunTile candidate{center.x + offset.x, center.y + offset.y};
        if (RunTileFree(room, room->Coll, candidate.x, candidate.y)) {
            landing = candidate;
            return true;
        }
    }
    // On recycled floors the center can be walkable but lack a clear 3x3
    // footprint. Stay connected to it and leave room for all three exits.
    if (!smallPreset || !RunFloorOpen(room->Coll, center.x, center.y, center)) return false;
    const auto exits = RoguelikeSummitGeometry::PortalTriangle({center.x, center.y}, nullptr, smallPreset);
    for (const RunTile step : {RunTile{0,1}, RunTile{-1,0}, RunTile{1,0}, RunTile{0,-1}}) {
        for (int distance = 1; distance <= 4; ++distance) {
            const RunTile tile{center.x + step.x * distance, center.y + step.y * distance};
            if (!RunFloorOpen(room->Coll, tile.x, tile.y, center)) break;
            if (distance == 1 || !RunTileFree(room, room->Coll, tile.x, tile.y)) continue;
            if (std::any_of(exits.begin(), exits.end(), [&](const auto& exit) {
                    return RunTileDistance(tile, {exit.x, exit.y}) < 3;
                })) continue;
            landing = tile;
            return true;
        }
    }
    return false;
}
bool PrepareSummitRooms(Act* act, int level, Level* area, ZoneSlot& zone,
    Room1*& centerRoom, RunTile& center, RunTile& landing, std::string& error);
bool PrepareEventRoom(UnitAny* player, ActMisc* misc, int level, ZoneSlot& zone,
    Room1*& room, RunTile& landing, std::string& error) {
    // #10816 searches around a campaign warp before returning a room. With
    // no warp it can halt on a blocked map midpoint. Initialize the level
    // directly, then activate only the room containing our authored plaza.
    TargetStatus status;
    if (!TargetAvailable(player, level, &status) || !SummitRoomDataBindings(error)) {
        if (error.empty()) error = "event destination is already generated";
        return false;
    }
    Level* area = status.target ? status.target : D2COMMON_GetLevel(misc, level);
    if (!Readable(area, sizeof(Level)) || area->pMisc != misc ||
        area->dwLevelNo != static_cast<DWORD>(level)) {
        error = "event level allocation failed";
        return false;
    }
    if (!status.generated) D2COMMON_InitLevel(area);
    if (SummitEvent(zone.kind) && zone.kind != Pending::ZoneKind::Shrine &&
        zone.kind != Pending::ZoneKind::Chest) {
        RunTile center{};
        return PrepareSummitRooms(misc->pAct, level, area, zone, room, center, landing, error);
    }
    const auto& town = *zone.preset;
    if (area->dwSizeX != town.width || area->dwSizeY != town.height) {
        error = "generated event dimensions differ from installed preset";
        return false;
    }
    const RunTile plaza{int(area->dwPosX) * 5 + town.plaza.x,
                        int(area->dwPosY) * 5 + town.plaza.y};
    if (AcquireSummitRoom(misc->pAct, level, area, plaza.x / 5, plaza.y / 5, zone, room, error) &&
        FindSummitLanding(room, plaza, landing)) return true;
    if (error.empty()) error = "event plaza has no walkable landing";
    AppendForgeLeaseReleaseError(zone, error);
    return false;
}
bool PrepareSummitRooms(Act* act, int level, Level* area, ZoneSlot& zone,
    Room1*& centerRoom, RunTile& center, RunTile& landing, std::string& error) {
    RoguelikeSummitGeometry::Tile authored{};
    if (!Readable(area, sizeof(Level)) || !ConfiguredEventMapBound(level, area) ||
        !RoguelikeSummitGeometry::WorldCenter(area->dwPosX, area->dwPosY,
            area->dwSizeX, area->dwSizeY, authored, zone.preset, zone.smallPreset)) {
        error = "authenticated Summit geometry is invalid";
        return false;
    }
    center = {authored.x, authored.y};
    if (zone.summitRoomLeaseCount) {
        error = "Summit room leases already exist for this destination";
        return false;
    }
    const int centerTileX = center.x / RoguelikeSummitGeometry::kSubtilesPerTile;
    const int centerTileY = center.y / RoguelikeSummitGeometry::kSubtilesPerTile;
    if (!AcquireSummitRoom(act, level, area, centerTileX, centerTileY,
            zone, centerRoom, error)) goto rollback;
    {
        RunTile mapped{};
        if (!SummitCenter(centerRoom, level, mapped) ||
            mapped.x != center.x || mapped.y != center.y) {
            error = "Summit center Room2 does not own the authored center";
            goto rollback;
        }
    }
    for (const auto& tile : RoguelikeSummitGeometry::Triangle(authored)) {
        Room1* actorRoom = nullptr;
        if (!AcquireSummitRoom(act, level, area,
                tile.x / RoguelikeSummitGeometry::kSubtilesPerTile,
                tile.y / RoguelikeSummitGeometry::kSubtilesPerTile,
                zone, actorRoom, error))
            goto rollback;
    }
    for (const auto& tile : RoguelikeSummitGeometry::PortalTriangle(authored, zone.preset, zone.smallPreset)) {
        Room1* portalRoom = nullptr;
        if (!AcquireSummitRoom(act, level, area,
                tile.x / RoguelikeSummitGeometry::kSubtilesPerTile,
                tile.y / RoguelikeSummitGeometry::kSubtilesPerTile,
                zone, portalRoom, error))
            goto rollback;
    }
    if (!FindSummitLanding(centerRoom, center, landing, zone.smallPreset)) {
        error = "no safe landing near the authenticated event center";
        goto rollback;
    }
    return true;
rollback:
    {
        std::string releaseError;
        if (!ReleaseSummitRoomLeases(zone, releaseError))
            error += "; " + releaseError;
    }
    return false;
}
// Emitted only for a rejected Forge warp; inspect the already-generated room
// without moving the player or relaxing any of the landing safeguards.
json SummitCenterDiagnostic(Room1* room, int level) {
    json detail = {{"level_id", level}};
    if (!Readable(room, sizeof(Room1)) ||
        !Readable(room->pRoom2, sizeof(Room2)) ||
        !Readable(room->pRoom2->pLevel, sizeof(Level))) return detail;
    const Room2* metadata = room->pRoom2;
    const Level* area = metadata->pLevel;
    detail["level_bounds"] = {{"x", area->dwPosX}, {"y", area->dwPosY},
        {"width", area->dwSizeX}, {"height", area->dwSizeY}};
    detail["room_bounds"] = {{"x", metadata->dwPosX}, {"y", metadata->dwPosY},
        {"width", metadata->dwSizeX}, {"height", metadata->dwSizeY}};
    detail["room_level_id"] = area->dwLevelNo;
    RoguelikeSummitGeometry::Tile mapped{};
    detail["one_room_mapping"] = RoguelikeSummitGeometry::Center(
        area->dwPosX, area->dwPosY, area->dwSizeX, area->dwSizeY,
        metadata->dwPosX, metadata->dwPosY,
        metadata->dwSizeX, metadata->dwSizeY, mapped, zoneSlots[level].preset, zoneSlots[level].smallPreset);
    if (!RoguelikeSummitGeometry::WorldCenter(area->dwPosX, area->dwPosY,
            area->dwSizeX, area->dwSizeY, mapped, zoneSlots[level].preset, zoneSlots[level].smallPreset)) return detail;
    const RunTile center{mapped.x, mapped.y};
    detail["authored_center"] = {{"x", center.x}, {"y", center.y}};
    if (!Readable(room->Coll, sizeof(CollMap))) return detail;
    const CollMap* map = room->Coll;
    detail["collision_bounds"] = {{"x", map->dwPosGameX}, {"y", map->dwPosGameY},
        {"width", map->dwSizeGameX}, {"height", map->dwSizeGameY}};
    const uint64_t cells = uint64_t(map->dwSizeGameX) * map->dwSizeGameY;
    detail["collision_readable"] = cells && cells <= 65536 &&
        Readable(map->pMapStart, size_t(cells) * sizeof(WORD));
    const int64_t mx = int64_t(center.x) - map->dwPosGameX;
    const int64_t my = int64_t(center.y) - map->dwPosGameY;
    detail["center_in_collision"] = mx >= 1 && my >= 1 &&
        mx < int64_t(map->dwSizeGameX) - 1 &&
        my < int64_t(map->dwSizeGameY) - 1;
    if (!detail["collision_readable"].get<bool>() ||
        !detail["center_in_collision"].get<bool>()) return detail;
    json flags = json::array();
    for (int dy = -1; dy <= 1; ++dy) {
        json row = json::array();
        for (int dx = -1; dx <= 1; ++dx)
            row.push_back(map->pMapStart[
                size_t(my + dy) * map->dwSizeGameX + size_t(mx + dx)]);
        flags.push_back(std::move(row));
    }
    detail["collision_3x3"] = std::move(flags);
    detail["tile_clearance"] = RunTileClearance(map, center.x, center.y);
    unsigned nearby = 0;
    detail["occupants_complete"] = VisitRunOccupants(room, [&](int ux, int uy) {
        if (std::abs(center.x - ux) <= 2 && std::abs(center.y - uy) <= 2) {
            if (!nearby) detail["first_nearby"] = {{"x", ux}, {"y", uy}};
            ++nearby;
        }
        return true;
    });
    detail["nearby_count"] = nearby;
    return detail;
}


// Only materialize a collision view when the normal current-room plan cannot fit.
// Room borders may meet in world coordinates without an engine connection.
struct ChoiceFloor {
    struct Room { Room1* room; const CollMap* map; };
    std::vector<Room> rooms;
    std::vector<uint16_t> owners;
    int x = 0, y = 0, width = 0, height = 0;
    size_t Index(int px, int py) const {
        return size_t(py - y) * width + size_t(px - x);
    }
    RunTile Tile(size_t at) const {
        return {x + int(at % width), y + int(at / width)};
    }
    bool Contains(int px, int py) const {
        return px >= x && py >= y && px - x < width && py - y < height;
    }
};

bool BuildChoiceFloor(Level* level, const RunTile& entry, ChoiceFloor& floor) {
    constexpr unsigned roomLimit = 512;
    constexpr uint64_t cellLimit = 750 * 750;
    int x0 = UINT16_MAX, y0 = UINT16_MAX, x1 = 0, y1 = 0;
    unsigned visited = 0;
    for (Room2* metadata = level->pRoom2First; metadata; metadata = metadata->pRoom2Next) {
        if (++visited > roomLimit || !Readable(metadata, sizeof(Room2)) ||
            metadata->pLevel != level) return false;
        Room1* room = metadata->pRoom1;
        if (!room) continue;
        if (!Readable(room, sizeof(Room1)) || room->pRoom2 != metadata ||
            !Readable(room->Coll, sizeof(CollMap))) return false;
        const CollMap* m = room->Coll;
        const uint64_t right = uint64_t(m->dwPosGameX) + m->dwSizeGameX;
        const uint64_t bottom = uint64_t(m->dwPosGameY) + m->dwSizeGameY;
        const uint64_t count = uint64_t(m->dwSizeGameX) * m->dwSizeGameY;
        if (right > UINT16_MAX || bottom > UINT16_MAX || !count || count > 65536 ||
            !Readable(m->pMapStart, size_t(count) * sizeof(WORD))) return false;
        x0 = (std::min)(x0, int(m->dwPosGameX)); y0 = (std::min)(y0, int(m->dwPosGameY));
        x1 = (std::max)(x1, int(right)); y1 = (std::max)(y1, int(bottom));
        floor.rooms.push_back({room, m});
    }
    if (floor.rooms.empty() || uint64_t(x1 - x0) * (y1 - y0) > cellLimit) return false;
    floor.x = x0; floor.y = y0; floor.width = x1 - x0; floor.height = y1 - y0;
    floor.owners.resize(size_t(floor.width) * floor.height);
    for (size_t i = 0; i < floor.rooms.size(); ++i) {
        const CollMap* m = floor.rooms[i].map;
        for (DWORD dy = 0; dy < m->dwSizeGameY; ++dy) for (DWORD dx = 0; dx < m->dwSizeGameX; ++dx) {
            const int x = int(m->dwPosGameX + dx), y = int(m->dwPosGameY + dy);
            uint16_t& owner = floor.owners[floor.Index(x, y)];
            // Overlapping collision snapshots are ambiguous; don't stitch through them.
            if (owner) owner = UINT16_MAX;
            else owner = RunFloorOpen(m, x, y, entry) ? uint16_t(i + 1) : UINT16_MAX;
        }
    }
    return floor.Contains(entry.x, entry.y);
}

bool ChoiceRoomsConnected(const Room1* from, const Room1* to) {
    return from->dwRoomsNear && from->dwRoomsNear <= 256 &&
        Readable(from->pRoomsNear, size_t(from->dwRoomsNear) * sizeof(Room1*)) &&
        std::find(from->pRoomsNear, from->pRoomsNear + from->dwRoomsNear, to) !=
            from->pRoomsNear + from->dwRoomsNear;
}

void WalkChoiceFloor(const ChoiceFloor& floor, const RunTile& entry,
    const RunLayout* layout, std::vector<BYTE>& visited, std::vector<size_t>& queue) {
    const auto blocked = [&](const RunTile& tile) {
        if (!layout) return false;
        for (unsigned i = 0; i < layout->actorCount; ++i)
            if (RunTileDistance(tile, layout->actors[i]) <= 1) return true;
        return std::any_of(layout->portals.begin(), layout->portals.end(),
            [&](const RunTile& portal) { return RunTileDistance(tile, portal) <= 1; });
    };
    const size_t start = floor.Index(entry.x, entry.y);
    if (!floor.owners[start] || floor.owners[start] == UINT16_MAX || blocked(entry)) return;
    visited[start] = 1;
    queue.push_back(start);
    for (size_t head = 0; head < queue.size(); ++head) {
        const size_t cell = queue[head];
        const RunTile here = floor.Tile(cell);
        const uint16_t from = floor.owners[cell];
        for (const RunTile delta : {RunTile{1,0}, RunTile{-1,0}, RunTile{0,1}, RunTile{0,-1}}) {
            const RunTile next{here.x + delta.x, here.y + delta.y};
            if (!floor.Contains(next.x, next.y)) continue;
            const size_t at = floor.Index(next.x, next.y);
            const uint16_t to = floor.owners[at];
            if (!to || to == UINT16_MAX || visited[at] || blocked(next)) continue;
            if (from != to && !ChoiceRoomsConnected(
                    floor.rooms[from - 1].room, floor.rooms[to - 1].room)) continue;
            visited[at] = 1;
            queue.push_back(at);
        }
    }
}

bool ChoicePortalsAccessible(const ChoiceFloor& floor, const RunTile& entry,
    const RunLayout& layout, std::vector<BYTE>& visited, std::vector<size_t>& queue) {
    std::fill(visited.begin(), visited.end(), 0);
    queue.clear();
    WalkChoiceFloor(floor, entry, &layout, visited, queue);
    const auto approach = [&](const RunTile& target) {
        for (int dy = -2; dy <= 2; ++dy) for (int dx = -2; dx <= 2; ++dx) {
            const int x = target.x + dx, y = target.y + dy;
            if (floor.Contains(x, y) && visited[floor.Index(x, y)]) return true;
        }
        return false;
    };
    for (const RunTile& portal : layout.portals)
        if (portal.x && !approach(portal)) return false;
    for (unsigned i = 0; i < layout.actorCount; ++i)
        if (!approach(layout.actors[i])) return false;
    return true;
}
bool PlanSummitForgeLayout(Room1* room, UnitAny* player, int level,
    unsigned actorCount, RunLayout& layout) {
    if (level < 13 || level >= 255 ||
        actorCount > RoguelikeSummitGeometry::kTomeOffsets.size() ||
        !player || !Readable(player->pPath, sizeof(Path)) ||
        !Readable(room, sizeof(Room1)) ||
        !Readable(room->pRoom2, sizeof(Room2)) ||
        !Readable(room->pRoom2->pLevel, sizeof(Level)) ||
        room->pRoom2->pLevel->dwLevelNo != static_cast<DWORD>(level) ||
        !ConfiguredEventMapBound(level, room->pRoom2->pLevel)) return false;
    Level* area = room->pRoom2->pLevel;
    RoguelikeSummitGeometry::Tile center{};
    if (!RoguelikeSummitGeometry::WorldCenter(area->dwPosX, area->dwPosY,
            area->dwSizeX, area->dwSizeY, center, zoneSlots[level].preset, zoneSlots[level].smallPreset)) return false;
    const RunTile entry{player->pPath->xPos, player->pPath->yPos};
    ChoiceFloor floor;
    if (!BuildChoiceFloor(room->pRoom2->pLevel, entry, floor) ||
        !floor.Contains(center.x, center.y)) return false;
    std::vector<BYTE> reachable(floor.owners.size()), checked(floor.owners.size());
    std::vector<size_t> queue, checkedQueue;
    WalkChoiceFloor(floor, entry, nullptr, reachable, queue);
    const size_t centerIndex = floor.Index(center.x, center.y);
    if (!reachable[centerIndex]) return false;
    layout = {};
    layout.portalRoom = room;
    layout.actorCount = actorCount;
    const auto triangle = actorCount ? RoguelikeSummitGeometry::Triangle(center) :
        RoguelikeSummitGeometry::PortalTriangle(center, zoneSlots[level].preset, zoneSlots[level].smallPreset);
    const unsigned count = actorCount ? actorCount : static_cast<unsigned>(triangle.size());
    for (unsigned index = 0; index < count; ++index) {
        const auto ideal = triangle[index];
        bool placed = false;
        // Prefer the reflected vertex; allow a small nudge for room-edge clearance.
        const int radius = actorCount ? 0 : 3;
        for (int distance = 0; distance <= radius && !placed; ++distance) {
            for (int dy = -distance; dy <= distance && !placed; ++dy) {
                const int dx = distance - std::abs(dy);
                for (int sign = -1; sign <= (dx ? 1 : -1); sign += 2) {
                    const RunTile tile{ideal.x + sign * dx, ideal.y + dy};
                    if (!floor.Contains(tile.x, tile.y)) continue;
                    const auto cell = floor.Index(tile.x, tile.y);
                    const uint16_t owner = floor.owners[cell];
                    if (!reachable[cell] || !owner || owner == UINT16_MAX) continue;
                    const ChoiceFloor::Room& target = floor.rooms[owner - 1];
                    bool leased = false;
                    for (unsigned lease = 0;
                         lease < zoneSlots[level].summitRoomLeaseCount; ++lease) {
                        const auto& held = zoneSlots[level].summitRoomLeases[lease];
                        if (held.held && held.room2 == target.room->pRoom2)
                            leased = true;
                    }
                    if (!leased || !RunTileFree(target.room, target.map, tile.x, tile.y))
                        continue;
                    if (actorCount) {
                        layout.actors[index] = tile;
                        layout.actorRooms[index] = target.room;
                    } else {
                        layout.portals[index] = tile;
                        layout.portalRooms[index] = target.room;
                    }
                    placed = true;
                    break;
                }
            }
        }
        if (!placed) return false;
    }
    return ChoicePortalsAccessible(floor, entry, layout, checked, checkedQueue);
}

bool PlanSanctuaryLayout(Room1* current, UnitAny* player, RunLayout& layout) {
    if (PlanRunLayout(current, player, 7, layout, true)) return true;
    if (!player || !player->pPath || !Readable(current, sizeof(Room1)) ||
        !Readable(current->pRoom2, sizeof(Room2)) ||
        !Readable(current->pRoom2->pLevel, sizeof(Level))) return false;
    const RunTile entry{player->pPath->xPos, player->pPath->yPos};
    ChoiceFloor floor;
    if (!BuildChoiceFloor(current->pRoom2->pLevel, entry, floor)) return false;
    std::vector<BYTE> visited(floor.owners.size()), check(floor.owners.size());
    std::vector<size_t> cells, checked;
    WalkChoiceFloor(floor, entry, nullptr, visited, cells);
    std::vector<unsigned> seen(floor.rooms.size()), attempts(floor.rooms.size());
    for (size_t cell : cells) {
        const size_t index = floor.owners[cell] - 1;
        const unsigned ordinal = seen[index]++;
        if (attempts[index] >= 16 || (ordinal && ordinal % 24)) continue;
        ++attempts[index];
        if (PlanRunLayoutFrom(floor.rooms[index].room, floor.Tile(cell), 7, layout, true) &&
            ChoicePortalsAccessible(floor, entry, layout, check, checked)) return true;
    }
    return false;
}

bool PortalInView(RunTile entry, RunTile tile) {
    // Bound both isometric screen axes (dx - dy and dx + dy), even on
    // diagonals. At 16x8 pixels per subtile this leaves room for the HUD.
    return std::abs(tile.x - entry.x) + std::abs(tile.y - entry.y) <= 16;
}
unsigned PlanClearChoices(Room1* current, UnitAny* player, RunLayout& layout,
    const RunLayout* preferred = nullptr, bool fixedExits = false) {
    if (!player || !player->pPath || !Readable(current, sizeof(Room1)) ||
        !Readable(current->pRoom2, sizeof(Room2)) ||
        !Readable(current->pRoom2->pLevel, sizeof(Level))) return 0;
    const RunTile entry{player->pPath->xPos, player->pPath->yPos};
    const auto visible = [&](const RunLayout& plan) {
        return std::all_of(plan.portals.begin(), plan.portals.end(),
            [&](RunTile tile) { return PortalInView(entry, tile); });
    };
    // Keep the exits certified with the formation, even when one is off screen.
    if (fixedExits && !preferred) return 0;
    if (preferred && (fixedExits || visible(*preferred))) {
        layout = *preferred;
        return 3;
    }
    if ((!preferred || !preferred->actorCount) &&
        PlanRunLayout(current, player, 0, layout) && visible(layout)) return 3;

    // Search outward from the actual player, never from a neighboring
    // room's entrance. Keep existing event actors and earlier exits usable.
    ChoiceFloor floor;
    if (!BuildChoiceFloor(current->pRoom2->pLevel, entry, floor)) return 0;
    std::vector<BYTE> visited(floor.owners.size()), check(floor.owners.size());
    std::vector<size_t> cells, checked;
    WalkChoiceFloor(floor, entry, nullptr, visited, cells);
    layout = {};
    if (preferred) {
        layout.actorCount = preferred->actorCount;
        layout.actors = preferred->actors;
    }
    unsigned count = 0;
    for (size_t cell : cells) {
        const RunTile tile = floor.Tile(cell);
        if (!PortalInView(entry, tile) || RunTileDistance(entry, tile) <= 2 ||
            std::any_of(layout.portals.begin(), layout.portals.begin() + count,
                [&](RunTile other) { return RunTileDistance(tile, other) < 5; })) continue;
        const auto& room = floor.rooms[floor.owners[cell] - 1];
        if (!RunTileFree(room.room, room.map, tile.x, tile.y)) continue;
        layout.portals[count] = tile;
        if (!ChoicePortalsAccessible(floor, entry, layout, check, checked)) {
            layout.portals[count] = {};
            continue;
        }
        layout.portalRooms[count] = room.room;
        if (++count == layout.portals.size()) break;
    }
    return count;
}
json CreatePortal(void* game, UnitAny* player, const Pending& request) {
    const int from = request.portalJob->first;
    const int to = request.portalJob->second;
    if (!ObservationTelemetry::MatchesContext(request.expectedEpoch, game, player))
        return {{"ok", false}, {"code", "stale_epoch"}, {"request_id", request.id}};
    if (!game || !player || player->dwType != UNIT_PLAYER || player->dwUnitId != request.playerId ||
        !player->pPath || !player->pPath->pRoom1 || !player->pPath->pRoom1->pRoom2 ||
        !player->pPath->pRoom1->pRoom2->pLevel ||
        player->pPath->pRoom1->pRoom2->pLevel->dwLevelNo != from)
        return {{"ok", false}, {"code", "wrong_source_area"}, {"request_id", request.id}};
    if (!TargetUnused(player, to))
        return TargetFailure(player, to, request.id);
    if (to != 20 && zoneSlots[to].configured &&
        (!request.zoneJob || request.zoneJob->level != to ||
        request.zoneJob->classId != zoneSlots[to].selectedClassId ||
        request.zoneJob->monsterClassCount != zoneSlots[to].selectedMonsterClassCount ||
        request.zoneJob->monsterClasses != zoneSlots[to].selectedMonsterClasses ||
        request.expectedEpoch != zoneEpoch || game != zoneGame))
        return Failure("configured arena cannot be reused for another portal");
    std::string error;
    const BYTE* entry = VerifiedPortalEntry(error);
    if (!entry) return Failure(error);
    if ((from >= 138 || to >= 138) && !InstallArenaActLookup(error))
        return Failure("scoped arena act lookup unavailable: " + error);
    Room1* room = D2COMMON_GetRoomFromUnit(player);
    int x, y;
    if (request.portalReplacementId) {
        UnitAny* selected = FindServerObject(game, request.portalReplacementId);
        if (!selected || selected->dwOwnerType == UNIT_OBJECT ||
            !Readable(selected->pObjectPath, sizeof(ObjectPath)) ||
            !Readable(selected->pObjectPath->pRoom1, sizeof(Room1)) ||
            !Readable(selected->pObjectPath->pRoom1->pRoom2, sizeof(Room2)) ||
            !Readable(selected->pObjectPath->pRoom1->pRoom2->pLevel, sizeof(Level)) ||
            selected->pObjectPath->pRoom1->pRoom2->pLevel->dwLevelNo != from ||
            D2COMMON_GetUnitDistance(player, selected) >= 9)
            return {{"ok", false}, {"code", "selected_trigger_moved"},
                {"request_id", request.id}};
        room = selected->pObjectPath->pRoom1;
        x = selected->pObjectPath->dwPosX;
        y = selected->pObjectPath->dwPosY;
        // Preserve the selected trigger until the stock pair has been verified.
        // Its occupied tile is the only authenticated, reachable choice site;
        // the stock constructor itself decides whether colocation is possible.
    } else {
        if (!room || !room->Coll) return Failure("source room unavailable");
        if (!FindPortalTile(room, player, x, y))
            return Failure("no safe unoccupied portal tile in source room");
    }
    if (!room || !room->Coll || !Readable(room->Coll, sizeof(CollMap)) ||
        x < 1 || y < 1 || x >= UINT16_MAX || y >= UINT16_MAX ||
        int64_t(x) < room->Coll->dwPosGameX ||
        int64_t(y) < room->Coll->dwPosGameY ||
        int64_t(x) >= int64_t(room->Coll->dwPosGameX) + room->Coll->dwSizeGameX ||
        int64_t(y) >= int64_t(room->Coll->dwPosGameY) + room->Coll->dwSizeGameY)
        return Failure("source portal tile outside verified room");
    UnitAny* portal = nullptr;
    int created = 0;
    auto constructor = reinterpret_cast<PortalConstructor>(const_cast<BYTE*>(entry));
    // MSVC x86 thiscall-like custom ABI: EAX actor, eight stack arguments.
    // The selected choice's existing tile is kept occupied until the
    // constructor returns a verified pair; no guessed room frees or moves.
    __asm {
        push 0
        push 60
        lea ecx, portal
        push ecx
        push to
        push y
        push x
        push room
        push game
        xor eax, eax
        call constructor
        mov created, eax
    }
    json result = {{"request_id", request.id}, {"source", "offline_server"},
        {"source_level", from}, {"destination_level", to},
        {"x", x}, {"y", y}, {"constructor_result", created}, {"object_id", nullptr}};
    if (portal && Readable(portal, sizeof(UnitAny)) && portal->dwType == UNIT_OBJECT &&
        portal->dwTxtFileNo == 60) result["object_id"] = portal->dwUnitId;
    result["ok"] = created == 1 && !result["object_id"].is_null();
    result["status"] = result["ok"] == true ? "created" : "uncertain";
    if (result["ok"] == true && portal->dwOwnerType == UNIT_OBJECT) {
        UnitAny* exit = FindServerObject(game, portal->dwOwnerId);
        if (exit && exit->dwOwnerType == UNIT_OBJECT && exit->dwOwnerId == portal->dwUnitId)
            result["return_object_id"] = exit->dwUnitId;
    }
    return result;
}

const wchar_t* RewardFocusName(Pending::RewardFocus reward) {
    switch (reward) {
    case Pending::RewardFocus::Equipment: return L"Equipment";
    case Pending::RewardFocus::Socketables: return L"Socket bases, gems, runes and jewels";
    case Pending::RewardFocus::Unique: return L"Unique gear";
    case Pending::RewardFocus::Set: return L"Set gear";
    case Pending::RewardFocus::Jewelry: return L"Jewelry";
    case Pending::RewardFocus::Charms: return L"Charms";
    }
    return L"Equipment";
}
// S13 SuperUniques rows are 0x34 bytes; the leading fields identify both
// the localized display name and the base monster class.
#pragma pack(push, 1)
struct PortalSuperUniqueNameRow {
    WORD id, name;
    int classId;
    BYTE reserved[0x2C];
};
#pragma pack(pop)
static_assert(sizeof(PortalSuperUniqueNameRow) == 0x34,
    "pinned S13 portal superunique row");
// The same plan drives the portal label and the server constructors.
RoguelikeInvaders::Plan EncounterPlan(int depth, unsigned player, int area,
    int monster, int density, const json& overrides) {
    using namespace RoguelikeInvaders;
    auto plan = Roll(depth, player, area, monster, density);
    if (overrides.is_null()) return plan;
    const auto seed = Mix(depth) ^ Mix((unsigned(area) << 16) | unsigned(monster)) ^
        Mix(unsigned(density) + 0x9e3779b9u);
    if (overrides.contains("hunters")) {
        plan.hunters = overrides["hunters"].get<int>();
        if (overrides.contains("first")) plan.nemesis = nemeses[overrides["first"].get<int>()];
        if (plan.hunters == 2)
            plan.secondNemesis = nemeses[overrides.value("second", int(Mix(seed ^ 0x27d4eb2du) % 7))];
    }
    if (overrides.contains("mercenaries")) {
        plan.SetSquad(overrides["mercenaries"].get<int>(), seed, overrides.value("company", -1));
    }
    return plan;
}
const wchar_t* PortalBossName(const Pending::Zone& zone) {
    if (zone.bossSuperuniqueId < 0) return nullptr;
    sgptDataTable* table = Tables();
    if (!table || !table->dwSuperUniquesRecs ||
        table->dwSuperUniquesRecs > 1024 ||
        static_cast<DWORD>(zone.bossSuperuniqueId) >= table->dwSuperUniquesRecs ||
        !Readable(table->pSuperUniquesTxt,
            size_t(table->dwSuperUniquesRecs) * sizeof(PortalSuperUniqueNameRow)))
        return nullptr;
    const PortalSuperUniqueNameRow& row =
        reinterpret_cast<const PortalSuperUniqueNameRow*>(
            table->pSuperUniquesTxt)[zone.bossSuperuniqueId];
    if (row.id != zone.bossSuperuniqueId || row.classId != zone.classId ||
        !row.name) return nullptr;
    const wchar_t* name = D2LANG_GetLocaleText(row.name);
    if (!name || !Readable(name, sizeof(wchar_t)) || wcsnlen_s(name, 48) == 48)
        return nullptr;
    return name;
}

bool CopyZoneAffixLabel(unsigned id, wchar_t (&name)[32]) {
    const char* source = ZoneAffixName(id);
    if (!source) return false;
    const int sourceLength = static_cast<int>(strnlen_s(source, 31));
    if (sourceLength <= 0) return false;
    const int written = MultiByteToWideChar(
        CODE_PAGE, 0, source, sourceLength, name, 32);
    if (written <= 0 || written >= 32) return false;
    name[written] = L'\0';
    return true;
}
bool AuthoredMapDimensions(const sgptDataTable& table, int target, DWORD& width, DWORD& height) {
    if (!table.pLvlDefs || target <= 0 || static_cast<DWORD>(target) >= table.dwLevelsRecs)
        return false;
    const BYTE* levelDef = table.pLvlDefs + size_t(target) * 0x9C;
    if (!Readable(levelDef, 0x9C)) return false;
    // Normal difficulty dimensions from the compiled LevelDef, not LevelsTxt.
    memcpy(&width, levelDef + 0x0C, sizeof(width));
    memcpy(&height, levelDef + 0x18, sizeof(height));
    return width && height;
}
std::uint64_t AuthoredMapTiles(const sgptDataTable& table, int target) {
    DWORD width, height;
    return AuthoredMapDimensions(table, target, width, height) ? std::uint64_t(width) * height : 0;
}
bool FormatChoiceName(wchar_t (&text)[2048], const wchar_t* monsterName,
    const Pending::Zone& zone, bool townEntry, const sgptDataTable& table, int target) {
    const wchar_t* displayName = monsterName;
    wchar_t prefixName[32]{}, suffixName[32]{};
    bool hasPrefix = false, hasSuffix = false;
    wchar_t groupName[64]{};
    if (zone.bossFormation.Extras()) {
        const auto& group = zone.bossFormation;
        const auto* first = RoguelikeBosses::FinaleName(zone.classId);
        const auto* second = RoguelikeBosses::FinaleName(group.second);
        const auto* third = RoguelikeBosses::FinaleName(group.third);
        if (!first || !second || (group.third >= 0 && !third)) return false;
        if (third) swprintf_s(groupName, L"%ls, %ls, %ls", first, second, third);
        else swprintf_s(groupName, L"%ls, %ls", first, second);
        displayName = groupName;
    } else if (BossZone(zone.kind) && zone.classId == RoguelikeBosses::kUberTristram) {
        displayName = L"Uber Tristram";
    } else if (BossZone(zone.kind) && zone.classId == RoguelikeBosses::kRathmaAndMendeln) {
        displayName = L"Rathma and Mendeln";
    } else if (BossZone(zone.kind) && zone.classId == 989) {
        displayName = L"Uber Ancients";
    } else if (BossZone(zone.kind) && zone.bossSuperuniqueId >= 0) {
        displayName = PortalBossName(zone);
        if (!displayName) return false;
    }
    if (zone.uberTier && displayName) {
        swprintf_s(groupName, L"%ls (Tier %d)", displayName, zone.uberTier);
        displayName = groupName;
    }
    const bool showAffixName = !townEntry &&
        zone.kind == Pending::ZoneKind::Monster &&
        (zone.affixes.quality == RoguelikeAffixes::Quality::Magic ||
         zone.affixes.quality == RoguelikeAffixes::Quality::Rare);
    if (showAffixName) {
        D2MagicAffixDataTbl* tables =
            D2COMMON_10492_DATATBLS_GetMagicAffixDataTables();
        if (!tables || !Readable(tables, sizeof(*tables)) ||
            !tables->pMagicAffixTxt || !tables->pMagicSuffix ||
            !tables->pMagicPrefix || !tables->pAutoMagic ||
            tables->nMagicAffixTxtRecordCount <= 0 ||
            tables->nMagicAffixTxtRecordCount > 32768 ||
            !Readable(tables->pMagicAffixTxt,
                size_t(tables->nMagicAffixTxtRecordCount) * sizeof(AutoMagicTxt)) ||
            zone.affixes.count > zone.affixes.modifiers.size()) return false;
        // Rare zones can roll multiple modifiers per orientation; use the first
        // rolled name of each kind while listing every effect below it.
        for (unsigned i = 0; i < zone.affixes.count; ++i) {
            const unsigned id = zone.affixes.modifiers[i].id;
            const AutoMagicTxt* affix = ZoneAffix(id);
            if (id != kZoneAreaAffix &&
                (!affix || affix < tables->pMagicSuffix ||
                 affix >= tables->pAutoMagic)) return false;
            const bool prefix = id == kZoneAreaAffix ||
                affix >= tables->pMagicPrefix;
            if (prefix && !hasPrefix) {
                if (!CopyZoneAffixLabel(id, prefixName)) return false;
                hasPrefix = true;
            } else if (!prefix && !hasSuffix) {
                if (!CopyZoneAffixLabel(id, suffixName)) return false;
                hasSuffix = true;
            }
        }
    }
    RoguelikePortalLabels::Request request;
    if (townEntry) {
        request.kind = RoguelikePortalLabels::Kind::TownEntry;
    } else if (zone.kind == Pending::ZoneKind::Merchant) {
        request.kind = RoguelikePortalLabels::Kind::Merchant;
    } else if (zone.kind == Pending::ZoneKind::Shrine) {
        request.kind = RoguelikePortalLabels::Kind::Shrine;
    } else if (zone.kind == Pending::ZoneKind::Chest) {
        request.kind = RoguelikePortalLabels::Kind::Chest;
    } else if (zone.kind == Pending::ZoneKind::Imbue) {
        request.kind = RoguelikePortalLabels::Kind::Imbue;
    } else if (zone.kind == Pending::ZoneKind::Malus) {
        request.kind = RoguelikePortalLabels::Kind::Malus;
    } else if (zone.kind == Pending::ZoneKind::TreasureFallen) {
        request.kind = RoguelikePortalLabels::Kind::TreasureFallen;
    } else if (zone.kind == Pending::ZoneKind::Armory) {
        request.kind = RoguelikePortalLabels::Kind::Armory;
    } else if (zone.kind == Pending::ZoneKind::EvilUrns) {
        request.kind = RoguelikePortalLabels::Kind::EvilUrns;
    } else if (zone.kind == Pending::ZoneKind::Forge) {
        request.kind = RoguelikePortalLabels::Kind::Forge;
    } else if (BossZone(zone.kind)) {
        request.kind = RoguelikePortalLabels::Kind::Boss;
        request.uber = UberOffer(zone);
    } else {
        request.kind = RoguelikePortalLabels::Kind::Monster;
        if (runPlayer) {
            const auto plan = EncounterPlan(zone.absoluteDepth,
                runPlayer->dwTxtFileNo, target, zone.classId, zone.density, zone.encounter);
            request.twin = plan.hunters != 0;
            request.company = plan.company ? plan.company->name : nullptr;
            request.reinforcement = plan.reinforcement ? plan.reinforcement->name : nullptr;
        }
        request.mapTiles = AuthoredMapTiles(table, target);
        request.quality = zone.affixes.quality;
        request.monsterPrefix = hasPrefix ? prefixName : nullptr;
        request.monsterSuffix = hasSuffix ? suffixName : nullptr;
        request.density = zone.density;
        request.stats = zone.affixes.stats.data();
        request.statCount = zone.affixes.statCount;
        request.reward = RewardFocusName(zone.reward);
        request.focus = zone.reward;
        request.rewardBonusBP = zone.reward == Pending::RewardFocus::Equipment ?
            zone.affixes.rewardBonusBP : RoguelikeLoot::DepthReward(
                zone.affixes.rewardBonusBP, zone.absoluteDepth, RoguelikeLoot::kBasisPoints);
    }
    request.monsterName = displayName;
    return RoguelikePortalLabels::Format(request, text, 2048);
}

constexpr int kSanctuaryWellClass = 111;
json CreateZoneShrine(void* game, Room1* room, int objectClass,
    BYTE shrineType, const RunTile& tile) {
    const bool well = objectClass == kSanctuaryWellClass;
    if ((!well && objectClass != 2) ||
        (well ? shrineType != 0 : shrineType < 6 || shrineType > 15))
        return Failure("unsupported sanctuary object");
    HMODULE server = GetModuleHandleA("D2Game.dll");
    const BYTE* factory = server ? reinterpret_cast<const BYTE*>(server) + 0xE1D90 : nullptr;
    const BYTE signature[] = {0x83, 0xec, 0x08, 0x56, 0x57, 0x8b, 0xf9};
    if (!factory || !Readable(factory, sizeof(signature)) ||
        memcmp(factory, signature, sizeof(signature)))
        return Failure("unrecognized S13 shrine object constructor");
    if (!room || !room->Coll ||
        !RunTileFree(room, room->Coll, tile.x, tile.y))
        return Failure("planned shrine tile obstructed");
    const int x = tile.x, y = tile.y;
    UnitAny* object = nullptr;
    __asm {
        push 0
        push 0
        push 1
        push room
        push game
        push y
        push x
        mov ecx, 2
        mov edx, objectClass
        call factory
        mov object, eax
    }
    if (!object || !Readable(object, sizeof(UnitAny)) ||
        object->dwType != UNIT_OBJECT ||
        object->dwTxtFileNo != static_cast<DWORD>(objectClass) ||
        object->dwMode != 0 ||
        !Readable(object->pObjectPath, sizeof(ObjectPath)) ||
        object->pObjectPath->pRoom1 != room ||
        !Readable(object->pObjectData, sizeof(ObjectData)))
        return Failure("neutral shrine creation uncertain; inspect room before retry");
    if (well) {
        const ObjectTxt* text = object->pObjectData->pTxt;
        if (!Readable(text, sizeof(ObjectTxt)) || text->nOperateFn != 22)
            return Failure("native well operation unavailable");
        return {{"ok", true}, {"status", "well_created"},
            {"object_id", object->dwUnitId}, {"class_id", objectClass},
            {"x", x}, {"y", y}};
    }
    // The interaction type controls the label; the server dispatches the
    // effect through the separate Shrines.txt record initialized by the factory.
    const BYTE originalType = object->pObjectData->Type;
    const DWORD originalRecord = object->pObjectData->_2[0];
    constexpr DWORD shrineRecordSize = 0xB8;
    if (!originalType || originalType > 22 ||
        originalRecord < originalType * shrineRecordSize ||
        !Readable(reinterpret_cast<void*>(originalRecord), shrineRecordSize) ||
        *reinterpret_cast<const BYTE*>(originalRecord) != originalType)
        return Failure("unrecognized initialized shrine record");
    const DWORD records = originalRecord - originalType * shrineRecordSize;
    for (BYTE code = 1; code <= 15; ++code) {
        const DWORD record = records + code * shrineRecordSize;
        if (!Readable(reinterpret_cast<void*>(record), shrineRecordSize) ||
            *reinterpret_cast<const BYTE*>(record) != code)
            return Failure("unrecognized shrine table layout");
    }
    const DWORD targetRecord = records + shrineType * shrineRecordSize;
    object->pObjectData->_2[0] = targetRecord;
    object->pObjectData->Type = shrineType;
    return {{"ok", true}, {"status", "shrine_created"},
        {"object_id", object->dwUnitId}, {"class_id", objectClass},
        {"x", x}, {"y", y}, {"shrine_type", object->pObjectData->Type}};
}
json CreateZoneChest(void* game, UnitAny* player, const RunTile& tile,
    Room1* plannedRoom = nullptr) {
    HMODULE server = GetModuleHandleA("D2Game.dll");
    const BYTE* factory = server ? reinterpret_cast<const BYTE*>(server) + 0xE1D90 : nullptr;
    const BYTE signature[] = {0x83, 0xec, 0x08, 0x56, 0x57, 0x8b, 0xf9};
    if (!factory || !Readable(factory, sizeof(signature)) ||
        memcmp(factory, signature, sizeof(signature)))
        return Failure("unrecognized S13 chest object constructor");
    Room1* room = plannedRoom ? plannedRoom : D2COMMON_GetRoomFromUnit(player);
    if (!room || !room->Coll ||
        !RunTileFree(room, room->Coll, tile.x, tile.y))
        return Failure("planned chest tile is no longer free and reachable");
    const int x = tile.x, y = tile.y;
    constexpr int objectClass = 397; // Pinned stock lockable sparkly chest.
    UnitAny* object = nullptr;
    __asm {
        push 0
        push 0
        push 1
        push room
        push game
        push y
        push x
        mov ecx, 2
        mov edx, objectClass
        call factory
        mov object, eax
    }
    if (!object || !Readable(object, sizeof(UnitAny)) ||
        object->dwType != UNIT_OBJECT ||
        object->dwTxtFileNo != objectClass || object->dwMode != 0 ||
        !Readable(object->pObjectPath, sizeof(ObjectPath)) ||
        object->pObjectPath->pRoom1 != room ||
        !Readable(object->pObjectData, sizeof(ObjectData)) ||
        !Readable(object->pObjectData->pTxt, sizeof(ObjectTxt)) ||
        object->pObjectData->pTxt->nOperateFn != 4)
        return Failure("native chest creation uncertain; inspect room before retry");
    object->pObjectData->ChestLocked = 0;
    return {{"ok", true}, {"status", "chest_created"},
        {"object_id", object->dwUnitId}, {"class_id", objectClass},
        {"locked", object->pObjectData->ChestLocked != 0},
        {"x", x}, {"y", y}};
}
bool RecordRunOwnedObject(void* game, UnitAny* player, UnitAny* unit, int area);
json CreateForgeObject(void* game, UnitAny* player, const RunTile& tile,
    unsigned effect, int area, Room1* plannedRoom) {
    if (effect >= RoguelikeProgression::forgeEffectCount)
        return Failure("Forge outcome is outside the token registry");
    if (!hookPairReady.load(std::memory_order_acquire))
        return Failure("authenticated Forge object dispatch is unavailable");
    HMODULE server = GetModuleHandleA("D2GAME.dll");
    const BYTE* factory = server ?
        reinterpret_cast<const BYTE*>(server) + 0xE1D90 : nullptr;
    const BYTE signature[] = {0x83, 0xec, 0x08, 0x56, 0x57, 0x8b, 0xf9};
    if (!factory || !Readable(factory, sizeof(signature)) ||
        memcmp(factory, signature, sizeof(signature)))
        return Failure("unrecognized S14 generic object constructor");
    Room1* room = plannedRoom ? plannedRoom : D2COMMON_GetRoomFromUnit(player);
    if (!room || !room->Coll ||
        !RunTileFree(room, room->Coll, tile.x, tile.y))
        return Failure("planned Forge object tile is no longer free");
    constexpr int objectClass = 193;
    UnitAny* object = nullptr;
    const int x = tile.x, y = tile.y;
    __asm {
        push 0
        push 0
        push 1
        push room
        push game
        push y
        push x
        mov ecx, 2
        mov edx, objectClass
        call factory
        mov object, eax
    }
    if (!object) return Failure("Lam Esen Tome constructor returned no unit");
    if (!Readable(object, sizeof(UnitAny))) {
        json failure = Failure("Lam Esen Tome constructor returned an unreadable unit");
        failure["cleanup_uncertain"] = true;
        return failure;
    }
    auto discard = [&]() {
        if (player->pPath && Readable(player->pPath, sizeof(Path)) &&
            player->pPath->pTargetUnit == object &&
            !ReleaseSelectedTarget(player)) return false;
        const char* reason = nullptr;
        if (!RemoveOwnedObject(game, player, object->dwUnitId, object,
                &reason, true)) return false;
        ForgetRunOwnedObject(game, object->dwUnitId, object);
        std::lock_guard<std::mutex> lock(mutex);
        choiceNames.erase(object->dwUnitId);
        return true;
    };
    if (object->dwType != UNIT_OBJECT || object->dwTxtFileNo != objectClass ||
        object->dwMode != 0 || !Readable(object->pObjectPath, sizeof(ObjectPath)) ||
        object->pObjectPath->pRoom1 != room ||
        !Readable(object->pObjectData, sizeof(ObjectData)) ||
        !Readable(object->pObjectData->pTxt, sizeof(ObjectTxt)) ||
        object->pObjectData->pTxt->nOperateFn != 28 ||
        !RecordRunOwnedObject(game, player, object, area)) {
        json failure = Failure("Lam Esen Tome creation or ownership validation failed");
        failure["cleanup_uncertain"] = !discard();
        return failure;
    }

    RoguelikePortalLabels::Request request{};
    request.kind = RoguelikePortalLabels::Kind::Forge;
    request.forgeOutcome = RoguelikeProgression::ForgeOutcome(
        static_cast<RoguelikeProgression::ForgeEffect>(effect));
    wchar_t label[2048]{};
    if (!request.forgeOutcome ||
        !RoguelikePortalLabels::Format(request, label, _countof(label))) {
        json failure = Failure("Forge object outcome label could not be formatted");
        failure["cleanup_uncertain"] = !discard();
        return failure;
    }
    ChoiceName name{};
    name.playerId = player->dwUnitId;
    name.source = area;
    name.epoch = runEpoch;
    wcscpy_s(name.text, label);
    {
        std::lock_guard<std::mutex> lock(mutex);
        choiceNames[object->dwUnitId] = std::move(name);
    }
    return {{"ok", true}, {"object_id", object->dwUnitId},
        {"class_id", objectClass}, {"effect", effect}, {"x", x}, {"y", y}};
}
bool RollbackForgeObjects(void* game, UnitAny* player, int level,
    unsigned count) {
    if (!game || !player || level < 1 || level >= 255) return false;
    bool complete = true;
    const ZoneSlot& forge = zoneSlots[level];
    for (unsigned index = 0; index < count && index < 3; ++index) {
        const DWORD id = forge.forgeObjectIds[index];
        if (!id) continue;
        UnitAny* object = FindServerObject(game, id, 193);
        if (object) {
            if (player->pPath && Readable(player->pPath, sizeof(Path)) &&
                player->pPath->pTargetUnit == object &&
                !ReleaseSelectedTarget(player)) {
                complete = false;
                continue;
            }
            const char* reason = nullptr;
            if (!RemoveOwnedObject(game, player, id, object, &reason, true)) {
                complete = false;
                continue;
            }
        }
        ForgetRunOwnedObject(game, id, object);
        std::lock_guard<std::mutex> lock(mutex);
        choiceNames.erase(id);
    }
    return complete;
}
// Generic S13 D2Game unit constructor (RVA E1D90), not the paired portal constructor.
bool RecordRunOwnedObject(void* game, UnitAny* player, UnitAny* unit, int area) {
    if (!game || !player || !unit || area < 1 || area >= 255 ||
        !Readable(unit, sizeof(UnitAny)) || unit->dwType != UNIT_OBJECT ||
        (unit->dwTxtFileNo != 60 && unit->dwTxtFileNo != 193 &&
         unit->dwTxtFileNo != kImbueAltarClass && unit->dwTxtFileNo != kMalusClass &&
         unit->dwTxtFileNo != kEvilUrnClass && !IsArmoryRackClass(unit->dwTxtFileNo)) ||
        !unit->pObjectPath ||
        !Readable(unit->pObjectPath, sizeof(ObjectPath)) ||
        (unit->dwTxtFileNo == 193 &&
         (!Readable(unit->pObjectData, sizeof(ObjectData)) ||
          !Readable(unit->pObjectData->pTxt, sizeof(ObjectTxt)) ||
          unit->pObjectData->pTxt->nOperateFn != 28)))
        return false;
    ObjectPath* path = unit->pObjectPath;
    if (!path->pRoom1 || !Readable(path->pRoom1, sizeof(Room1))) return false;
    Room1* room = path->pRoom1;
    if (!room->pRoom2 || !Readable(room->pRoom2, sizeof(Room2))) return false;
    Room2* room2 = room->pRoom2;
    if (!room2->pLevel || !Readable(room2->pLevel, sizeof(Level))) return false;
    Level* level = room2->pLevel;
    if (level->dwLevelNo != static_cast<DWORD>(area)) return false;
    for (size_t index = 0; index < runOwnedObjectCount; ++index) {
        const RunOwnedObject& owned = runOwnedObjects[index];
        if (owned.game == game && owned.unitId == unit->dwUnitId)
            return owned.unit == unit && owned.playerId == player->dwUnitId &&
                owned.path == path && owned.room == room &&
                owned.room2 == room2 && owned.level == level &&
                owned.area == static_cast<DWORD>(area) &&
                owned.classId == unit->dwTxtFileNo;
    }
    if (runOwnedObjectCount == kRunOwnedObjectCapacity) return false;
    runOwnedObjects[runOwnedObjectCount++] = {game, unit, path, room, room2,
        level, unit->dwUnitId, player->dwUnitId, static_cast<DWORD>(area),
        unit->dwTxtFileNo};
    return true;
}
bool IsRunOwnedTrigger(void* game, const Pending& request) {
    return request.townEntry ||
        (runGame.load(std::memory_order_acquire) == game &&
         request.expectedEpoch == runEpoch);
}

json CreateTrigger(void* game, UnitAny* player, const Pending& request,
    const RunTile* planned = nullptr, Room1* plannedRoom = nullptr) {
    if (!ObservationTelemetry::MatchesContext(request.expectedEpoch, game, player) ||
        !player || player->dwUnitId != request.playerId ||
        !player->pPath || !player->pPath->pRoom1 || !player->pPath->pRoom1->pRoom2 ||
        !player->pPath->pRoom1->pRoom2->pLevel ||
        player->pPath->pRoom1->pRoom2->pLevel->dwLevelNo != request.triggerSource)
        return Failure("stale game or wrong arena");
    if (!hookPairReady.load(std::memory_order_acquire) ||
        !request.triggerJob || *request.triggerJob <= 0 ||
        *request.triggerJob >= 255 || !TargetAvailable(player, *request.triggerJob))
        return Failure("choice destination was already generated or click unavailable");
    std::string error;
    if (!VerifiedPortalEntry(error)) return Failure(error);
    if ((*request.triggerJob >= 138 || request.triggerSource >= 138) &&
        !InstallArenaActLookup(error))
        return Failure("scoped arena act lookup unavailable: " + error);
    HMODULE server = GetModuleHandleA("D2Game.dll");
    const BYTE* factory = reinterpret_cast<const BYTE*>(server) + 0xE1D90;
    const BYTE signature[] = {0x83, 0xec, 0x08, 0x56, 0x57, 0x8b, 0xf9};
    if (!Readable(factory, sizeof(signature)) ||
        memcmp(factory, signature, sizeof(signature)))
        return Failure("unrecognized S13 object constructor");
    const Pending::Zone& roll = *request.zoneJob;
    sgptDataTable* table = Tables();
    if (!table || !table->pMonStatsTxt ||
        static_cast<DWORD>(roll.classId) >= table->dwMonStatsRecs ||
        !Readable(table->pMonStatsTxt + roll.classId, sizeof(MonStatsTxt)))
        return Failure("choice monster catalog unavailable");
    const wchar_t* monsterName =
        D2LANG_GetLocaleText(table->pMonStatsTxt[roll.classId].wNameStr);
    if (!monsterName || !Readable(monsterName, sizeof(wchar_t)) ||
        wcsnlen_s(monsterName, 48) == 48)
        return Failure("choice monster name unavailable");
    Room1* room = D2COMMON_GetRoomFromUnit(player);
    if (!room || !room->Coll) return Failure("source room unavailable");
    if (plannedRoom && plannedRoom != room) {
        if (!planned || !Readable(plannedRoom, sizeof(Room1)) ||
            !Readable(plannedRoom->pRoom2, sizeof(Room2)) ||
            plannedRoom->pRoom2->pRoom1 != plannedRoom ||
            plannedRoom->pRoom2->pLevel != room->pRoom2->pLevel ||
            !Readable(plannedRoom->Coll, sizeof(CollMap)))
            return Failure("planned choice room changed");
        room = plannedRoom;
    }
    int x, y;
    if (planned) {
        if (!RunTileFree(room, room->Coll, planned->x, planned->y))
            return {{"ok", false}, {"status", "tile_obstructed"},
                {"error", "planned choice tile obstructed"}};
        x = planned->x; y = planned->y;
    } else if (!FindPortalTile(room, player, x, y))
        return Failure("no safe unoccupied trigger tile");
    ChoiceName name{request.playerId, request.triggerSource, request.expectedEpoch, {}};
    if (request.resumeRun && request.resumeSnapshot) {
        RoguelikePortalLabels::Request resumeLabel;
        resumeLabel.kind = RoguelikePortalLabels::Kind::Resume;
        if (!RoguelikePortalLabels::Format(resumeLabel, name.text, 2048))
            return Failure("resume label could not be rendered");
    } else if (!FormatChoiceName(name.text, monsterName, roll,
            request.townEntry, *table, *request.triggerJob)) {
        return Failure("choice label could not be rendered");
    }
    UnitAny* trigger = nullptr;
    // ECX=unit type, EDX=object class; stack=x,y,game,room,1,1,0.
    __asm {
        push 0
        push 1
        push 1
        push room
        push game
        push y
        push x
        mov ecx, 2
        mov edx, 60
        call factory
        mov trigger, eax
    }
    const bool placed = trigger && Readable(trigger, sizeof(UnitAny)) &&
        trigger->dwType == UNIT_OBJECT && trigger->dwTxtFileNo == 60 &&
        Readable(trigger->pObjectPath, sizeof(ObjectPath)) &&
        trigger->pObjectPath->pRoom1 == room;
    const bool untouched = TargetAvailable(player, *request.triggerJob);
    const bool runOwned = IsRunOwnedTrigger(game, request);
    const bool tracked = !placed || !runOwned ||
        RecordRunOwnedObject(game, player, trigger, request.triggerSource);
    const DWORD triggerId = placed ? trigger->dwUnitId : 0;
    if (placed && runOwned && !tracked) {
        if (player->pPath->pTargetUnit == trigger)
            ReleaseSelectedTarget(player);
        if (!RemoveOwnedObject(game, player, triggerId, trigger))
            runError = "untracked run trigger could not be removed";
    }
    if (placed && untouched && tracked) {
        std::lock_guard<std::mutex> lock(mutex);
        choiceNames[triggerId] = std::move(name);
    }
    return {{"ok", placed && untouched && tracked},
        {"status", placed && untouched && tracked ? "created" : "uncertain"},
        {"request_id", request.id}, {"source", "offline_server"},
        {"source_level", request.triggerSource}, {"destination_level", *request.triggerJob},
        {"object_id", placed ? json(triggerId) : json(nullptr)},
        {"zone_kind", static_cast<int>(roll.kind)},
        {"reward_focus", static_cast<int>(roll.reward)},
        {"x", x}, {"y", y}, {"destinations_fresh", untouched},
        {"run_level", roll.depth ? json(roll.absoluteDepth ? roll.absoluteDepth : roll.depth) : json(nullptr)},
        {"zone_affixes", roll.depth ? ZoneAffixReceipt(roll.affixes) : json(nullptr)},
        {"monster_level", roll.monsterLevel}, {"density", roll.density},
        {"magic_find", roll.magicFind}};
}
// The pinned S13 destructor removes the server unit but does not broadcast its
// disappearance to this offline client. Both operations are required together.
bool RemoveOwnedObject(void* game, UnitAny* player, DWORD id, UnitAny* expected,
    const char** failureReason, bool commit) {
    auto fail = [&](const char* reason) {
        if (failureReason) *failureReason = reason;
        return false;
    };
    if (failureReason) *failureReason = nullptr;
    HMODULE server = GetModuleHandleA("D2Game.dll");
    if (!server) return fail("game_module_unavailable");
    if (!expected || !Readable(expected, sizeof(UnitAny)) ||
        (expected->dwTxtFileNo != 60 && expected->dwTxtFileNo != 193 &&
         expected->dwTxtFileNo != kImbueAltarClass && expected->dwTxtFileNo != kMalusClass &&
         expected->dwTxtFileNo != kEvilUrnClass && !IsArmoryRackClass(expected->dwTxtFileNo)) ||
        !player || !player->pPlayerData ||
        !Readable(player->pPlayerData, 0xA0) || !player->pPlayerData->pClient ||
        !Readable(player->pPlayerData->pClient, 0x1C4))
        return fail("cleanup_context_unavailable");
    void* client = player->pPlayerData->pClient;
    if (*reinterpret_cast<void**>(reinterpret_cast<BYTE*>(client) + 0x1A8) != game)
        return fail("client_game_changed");
    const DWORD expectedClass = expected->dwTxtFileNo;
    if (FindServerObject(game, id, expectedClass) != expected)
        return fail("owned_object_changed");
    if (!player->pPath || !Readable(player->pPath, sizeof(Path)))
        return fail("player_path_unavailable");
    if (player->pPath->pTargetUnit == expected)
        return fail("selected_target_not_released");
    const BYTE* destructor = reinterpret_cast<const BYTE*>(server) + 0xE20A0;
    const BYTE signature[] = {0x55,0x56,0x57,0x8b,0xf9,0x33,0xed,0x3b,0xfd};
    const BYTE* sender = reinterpret_cast<const BYTE*>(server) + 0x8A3E0;
    const BYTE senderSignature[] = {0x53,0x55,0x8b,0x6c,0x24,0x10,0x56,0x8b,0xf0};
    if (!Readable(destructor, sizeof(signature)) ||
        memcmp(destructor, signature, sizeof(signature)))
        return fail("unit_destructor_signature_changed");
    if (!Readable(sender, sizeof(senderSignature)) ||
        memcmp(sender, senderSignature, sizeof(senderSignature)))
        return fail("client_sender_signature_changed");
    if (!commit) return true;
    using RemoveUnit = void (__fastcall*)(void*, UnitAny*);
    reinterpret_cast<RemoveUnit>(const_cast<BYTE*>(destructor))(game, expected);
    if (FindServerObject(game, id, expectedClass))
        return fail("server_unit_removal_failed");
    BYTE packet[6] = {0x0A, UNIT_OBJECT, 0, 0, 0, 0};
    memcpy(packet + 2, &id, sizeof(id));
    __asm {
        push 6
        lea ecx, packet
        push ecx
        mov eax, client
        call sender
    }
    return true;
}
// The player path owns the selected target; clearing it does not mutate the
// target unit, which may already have been destroyed during death cleanup.
bool ReleaseSelectedTarget(UnitAny* player) {
    if (!player || !Readable(player->pPath, sizeof(Path))) return false;
    Path* path = player->pPath;
    if (!path->pTargetUnit) return true;
    std::string error;
    if (!LabProfile::VerifyCommon(error)) return false;
    HMODULE common = GetModuleHandleA("D2Common.dll");
    if (!common) return false;
    const BYTE* entry = reinterpret_cast<const BYTE*>(common) + 0x30E20;
    const BYTE signature[] = {0x8b,0x44,0x24,0x04,0x85,0xc0,0x75,0x07,
        0x68,0xdc,0x08,0,0};
    if (!Readable(entry, sizeof(signature)) ||
        memcmp(entry, signature, sizeof(signature)) ||
        reinterpret_cast<const BYTE*>(GetProcAddress(common, MAKEINTRESOURCEA(10420))) != entry)
        return false;
    using SetUnitTarget = void (__stdcall*)(UnitAny*, UnitAny*);
    reinterpret_cast<SetUnitTarget>(const_cast<BYTE*>(entry))(player, nullptr);
    return path->pTargetUnit == nullptr;
}
void ForgetRunOwnedObjectAt(size_t index) {
    if (index >= runOwnedObjectCount) return;
    for (size_t next = index + 1; next < runOwnedObjectCount; ++next)
        runOwnedObjects[next - 1] = runOwnedObjects[next];
    runOwnedObjects[--runOwnedObjectCount] = {};
}
void ForgetRunOwnedObject(void* game, DWORD id, UnitAny* expected) {
    for (size_t index = 0; index < runOwnedObjectCount; ++index) {
        const RunOwnedObject& owned = runOwnedObjects[index];
        if (owned.game == game && owned.unitId == id &&
            (!expected || owned.unit == expected)) {
            ForgetRunOwnedObjectAt(index);
            return;
        }
    }
}
bool RetireSelectedTownEntry(void* game, UnitAny* player, DWORD id,
    UnitAny* trigger, const char** failureReason) {
    if (!RemoveOwnedObject(game, player, id, trigger, failureReason)) return false;
    ForgetRunOwnedObject(game, id, trigger);
    std::lock_guard<std::mutex> lock(mutex);
    choiceNames.erase(id);
    return true;
}
void ForgetRunOwnedObjects() {
    runOwnedObjects.fill(RunOwnedObject{});
    runOwnedObjectCount = 0;
}
bool RunOwnedObjectMatches(void* game, const RunOwnedObject& owned,
    UnitAny* object) {
    if (owned.game != game || !object || !Readable(object, sizeof(UnitAny)) ||
        object != owned.unit || object->dwUnitId != owned.unitId ||
        object->dwType != UNIT_OBJECT ||
        object->dwTxtFileNo != owned.classId ||
        (object->dwTxtFileNo == 193 &&
         (!Readable(object->pObjectData, sizeof(ObjectData)) ||
          !Readable(object->pObjectData->pTxt, sizeof(ObjectTxt)) ||
          object->pObjectData->pTxt->nOperateFn != 28)) ||
        object->pObjectPath != owned.path ||
        !Readable(owned.path, sizeof(ObjectPath)) ||
        owned.path->pRoom1 != owned.room ||
        !Readable(owned.room, sizeof(Room1)) ||
        owned.room->pRoom2 != owned.room2 ||
        !Readable(owned.room2, sizeof(Room2)) ||
        owned.room2->pLevel != owned.level ||
        !Readable(owned.level, sizeof(Level)))
        return false;
    return owned.level->dwLevelNo == owned.area;
}
json RemoveRunOwnedObjects(void* game, UnitAny* player,
    int source = 0, bool commit = true, UnitAny* keepPortal = nullptr) {
    if (!game || !player || !Readable(player, sizeof(UnitAny)) ||
        !player->pPath || !Readable(player->pPath, sizeof(Path)))
        return Failure("run portal cleanup context unavailable");
    unsigned attempted = 0, removed = 0, alreadyAbsent = 0, failed = 0;
    std::array<DWORD, kRunOwnedObjectCapacity> clearedIds{};
    size_t clearedCount = 0;
    json failures = json::array();
    auto failObject = [&](DWORD id, const char* reason) {
        ++failed;
        failures.push_back({{"object_id", id}, {"reason", reason}});
    };
    for (size_t index = 0; index < runOwnedObjectCount;) {
        const RunOwnedObject owned = runOwnedObjects[index];
        if (owned.game != game || (source && owned.area != static_cast<DWORD>(source)) ||
            (keepPortal && (owned.classId != 60 || owned.unit == keepPortal))) {
            ++index;
            continue;
        }
        ++attempted;
        UnitAny* object = FindServerObject(game, owned.unitId, owned.classId);
        if (!object) {
            ++alreadyAbsent;
            if (commit) {
                clearedIds[clearedCount++] = owned.unitId;
                ForgetRunOwnedObjectAt(index);
            } else ++index;
            continue;
        }
        if (owned.playerId != player->dwUnitId) {
            failObject(owned.unitId, "owner_player_changed");
            ++index;
            continue;
        }
        if (object != owned.unit) {
            // The GUID now names a different unit; never remove that reused object.
            ++alreadyAbsent;
            if (commit) {
                clearedIds[clearedCount++] = owned.unitId;
                ForgetRunOwnedObjectAt(index);
            } else ++index;
            continue;
        }
        if (!RunOwnedObjectMatches(game, owned, object)) {
            failObject(owned.unitId, "owned_object_location_changed");
            ++index;
            continue;
        }
        if (player->pPath->pTargetUnit == object &&
            (!commit || !ReleaseSelectedTarget(player))) {
            failObject(owned.unitId, "selected_target_release_failed");
            ++index;
            continue;
        }
        const char* reason = nullptr;
        if (!RemoveOwnedObject(game, player, owned.unitId, object, &reason, commit)) {
            failObject(owned.unitId, reason ? reason : "object_removal_failed");
            ++index;
            continue;
        }
        if (commit) {
            ++removed;
            clearedIds[clearedCount++] = owned.unitId;
            ForgetRunOwnedObjectAt(index);
        } else ++index;
    }
    if (commit) {
        for (int area = 13; area <= 254; ++area) {
            if ((source && source != area) ||
                !zoneSlots[area].summitRoomLeaseCount) continue;
            const bool hasSummitObject = std::any_of(runOwnedObjects.begin(),
                runOwnedObjects.begin() + runOwnedObjectCount,
                [&](const RunOwnedObject& owned) {
                    return owned.game == game &&
                        owned.area == static_cast<DWORD>(area);
                });
            if (!hasSummitObject) {
                std::string leaseError;
                if (!ReleaseSummitRoomLeases(zoneSlots[area], leaseError))
                    failObject(0, "summit_room_lease_release_failed");
            }
        }
        std::lock_guard<std::mutex> lock(mutex);
        for (size_t index = 0; index < clearedCount; ++index)
            choiceNames.erase(clearedIds[index]);
    }
    json result = {{"ok", failed == 0},
        {"status", failed ? "uncertain" : commit ? "removed" : "ready"},
        {"attempted", attempted}, {"removed", removed},
        {"already_absent", alreadyAbsent}, {"failed", failed}};
    if (!failures.empty()) result["failures"] = std::move(failures);
    return result;
}
json RetireSourceChoices(void* game, UnitAny* player, int source,
    DWORD selectedId, UnitAny* selected) {
    bool selectedTracked = false;
    for (size_t index = 0; index < runOwnedObjectCount; ++index) {
        const RunOwnedObject& owned = runOwnedObjects[index];
        if (owned.game == game && owned.unitId == selectedId &&
            owned.unit == selected && owned.playerId == player->dwUnitId &&
            owned.area == static_cast<DWORD>(source)) {
            selectedTracked = true;
            break;
        }
    }
    if (!selectedTracked)
        return Failure("selected source choice ownership changed");
    // Preflight the entire source before the first irreversible removal.
    // Once warped, its Room1 may unload; never attempt that stale destructor.
    json preflight = RemoveRunOwnedObjects(game, player, source, false);
    if (!preflight.value("ok", false)) return preflight;
    return RemoveRunOwnedObjects(game, player, source);
}
#include "RoguelikeRecycle.inc"
void SetUberEvent(void* game, int level, int tier);

void RetireEncounter(void* game, UnitAny* player, int source) {
    if (!IsRunArenaLevel(source)) return;
    ZoneSlot& zone = zoneSlots[source];
    if (zone.kind == Pending::ZoneKind::Merchant)
        marketSaleLimit.store(0, std::memory_order_release);
    if (!zone.configured) return;
    zone.recycleError.clear();
    if (!CleanRetiredArena(game, player, source, zone.recycleError)) return;
    ServerMonsters::RetireNaturalZone(game, source);
    runCleared[source] = false;
    runPopulationReady[source] = false;
    runWholePopulationReady[source].store(false, std::memory_order_release);
    runEncounters[source] = 0;
    runBossUnit[source] = 0;
    runBossDefeats[source] = {};
    runShrineIds[source] = {};
    runClearRewardIds[source] = {};
    runChestIds[source] = {};
    runChestRewardIds[source] = {};
    runChestRewardCounts[source] = {};
    runChestSettled[source] = {};
    runChestUniqueIds[source] = {};
    runChestUniqueCounts[source] = 0;
    for (auto& guid : treasureTowerGuids[source]) guid.store(0, std::memory_order_release);
    zone.reusable = true;
}

// Native choices have no caller-supplied nonce. Keep only the latest selection
// for diagnostics; lab mutation receipts remain replay-protected independently.
std::string lastNativeSelection;
void CommitRunTransfer(const Pending& selected, int source, int destination) {
    runRouteParent[source] = -1;
    runRouteNext[1] = runRootLevel = destination;
    runRouteParent[destination] = 1;
    runUsedAreas[destination] = true;
    zoneSlots[destination].reusable = false;
    runRetiredDestinations.fill(false);
    std::lock_guard<std::mutex> lock(mutex);
    selectedTriggerEpochBySource.erase(destination);
    if (!lastNativeSelection.empty()) {
        portalReceipts.erase(lastNativeSelection);
        lastNativeSelection.clear();
    }
    for (auto it = ownedJobs.begin(); it != ownedJobs.end();) {
        const auto& job = it->second;
        if (!job->triggerJob || job->triggerSource != source || job->expectedEpoch != runEpoch) {
            ++it;
            continue;
        }
        if (job->fingerprint.empty() && !job->townEntry) {
            if (job.get() == &selected) lastNativeSelection = it->first;
            else portalReceipts.erase(it->first);
        } else if (job.get() != &selected) {
            portalReceipts.at(it->first).second["status"] = "retired";
        }
        it = ownedJobs.erase(it);
    }
}
// S13 D2Common ordinal 10816 creates the destination Room1 on demand from
// the authenticated Act and level ID. D2Game E19C0 performs the normal
// player transition, but neither path creates a paired portal object.
json WarpToFreshLevel(void* game, UnitAny* player, int level) {
    if (!TargetAvailable(player, level)) return Failure("warp destination is unavailable");
    std::string error;
    if (!LabProfile::VerifyCommon(error) || !LabProfile::VerifyServer(error))
        return Failure(error);
    if ((level >= 138 || UberArena(level)) && !InstallArenaActLookup(error))
        return Failure("scoped arena act lookup unavailable: " + error);
    auto* common = reinterpret_cast<const BYTE*>(GetModuleHandleA("D2Common.dll"));
    auto* server = reinterpret_cast<const BYTE*>(GetModuleHandleA("D2Game.dll"));
    if (!common || !server) return Failure("offline images unavailable");
    const BYTE* allocate = common + 0x3CDF0;
    const BYTE* transfer = server + 0xE19C0;
    const BYTE allocateSignature[] = {0x8b,0x4c,0x24,0x04,0x83,0xec,0x08};
    const BYTE transferSignature[] = {0x83,0xec,0x2c,0x53,0x55,0x8b,0x6c,0x24,0x3c};
    if (!Readable(allocate, sizeof(allocateSignature)) ||
        memcmp(allocate, allocateSignature, sizeof(allocateSignature)) ||
        reinterpret_cast<const BYTE*>(GetProcAddress(
            reinterpret_cast<HMODULE>(const_cast<BYTE*>(common)),
            MAKEINTRESOURCEA(10816))) != allocate ||
        !Readable(transfer, sizeof(transferSignature)) ||
        memcmp(transfer, transferSignature, sizeof(transferSignature)))
        return Failure("unrecognized native level constructor or transfer");
    Room1* source = D2COMMON_GetRoomFromUnit(player);
    if (!source || !Readable(source->pRoom2, sizeof(Room2)) ||
        !Readable(source->pRoom2->pLevel, sizeof(Level))) return Failure("source room unavailable");
    ActMisc* misc = source->pRoom2->pLevel->pMisc;
    if (!Readable(misc, sizeof(ActMisc)) || !Readable(misc->pAct, sizeof(Act)) ||
        misc->pAct->pMisc != misc) return Failure("source act mismatch");
    if (level >= 13 && level <= 254 && zoneSlots[level].configured &&
        SummitEvent(zoneSlots[level].kind) &&
        !ConfiguredEventMapBound(level))
        return Failure("event destination no longer matches its authenticated map");
    int x = 0, y = 0;
    using GenerateRoom = Room1* (__stdcall*)(Act*, int, int, int*, int*, int);
    const bool installed = level >= 138 && level <= 254 && zoneSlots[level].configured &&
        zoneSlots[level].preset;
    Room1* destination = nullptr;
    if (installed) {
        RunTile landing{};
        if (!PrepareEventRoom(player, misc, level, zoneSlots[level], destination, landing, error))
            return Failure(error);
        x = landing.x;
        y = landing.y;
    } else {
        destination = reinterpret_cast<GenerateRoom>(const_cast<BYTE*>(allocate))(
            misc->pAct, level, 11, &x, &y, 3);
    }
    if (!destination || !Readable(destination, sizeof(Room1)) ||
        !Readable(destination->pRoom2, sizeof(Room2)) ||
        !Readable(destination->pRoom2->pLevel, sizeof(Level)) ||
        destination->pRoom2->pLevel->dwLevelNo != static_cast<DWORD>(level) ||
        x <= 0 || x > UINT16_MAX || y <= 0 || y > UINT16_MAX)
        return Failure("game could not generate a valid destination room");
    if (level == 163) {
        // Stock final gate in Necropolis Void. The level's ordinary spawn
        // point is in the approach, hundreds of subtiles from the fight.
        constexpr RunTile gate{20120, 5145};
        RunTile landing{};
        Room1* room = nullptr;
        if (!AcquireSummitRoom(misc->pAct, level, destination->pRoom2->pLevel,
                gate.x / 5, gate.y / 5, zoneSlots[level], room, error) ||
            !FindSummitLanding(room, gate, landing)) {
            AppendForgeLeaseReleaseError(zoneSlots[level], error);
            return Failure("Void gate unavailable: " + error);
        }
        destination = room;
        x = landing.x;
        y = landing.y;
    }
    const bool summitForge = !installed && level >= 13 && level <= 254 &&
        zoneSlots[level].configured &&
        SummitEvent(zoneSlots[level].kind);
    if (summitForge) {
        RunTile center{}, landing{};
        Room1* centerRoom = nullptr;
        Level* area = destination->pRoom2->pLevel;
        if (!PrepareSummitRooms(misc->pAct, level, area, zoneSlots[level],
                centerRoom, center, landing, error)) {
            json failure = Failure(error.empty() ?
                "authenticated Summit room mapping is unavailable" : error);
            failure["summit_center"] = SummitCenterDiagnostic(destination, level);
            return failure;
        }
        destination = centerRoom;
        x = landing.x;
        y = landing.y;
    }
    int accepted = 0;
    // E19C0 passes ECX as the low (X) word and EAX as the high (Y) word
    // to D2Common ordinal 10533; these are not conventional EAX=X, ECX=Y.
    __asm {
        push 0
        push 0
        push player
        push game
        mov edx, destination
        mov ecx, x
        mov eax, y
        call transfer
        mov accepted, eax
    }
    if (!accepted && (summitForge || installed || level == 163)) {
        std::string error;
        if (!ReleaseSummitRoomLeases(zoneSlots[level], error))
            return Failure("Summit transfer rejected and room lease cleanup is uncertain: " +
                error);
    }
    return {{"ok", accepted != 0}, {"status", accepted ? "transition_requested" : "transfer_rejected"},
        {"destination_level", level}, {"x", x}, {"y", y}};
}
// Room generation can place nests, but the supplemental constructor cannot.
// Preserve natural spawners and use their data-defined offspring for pack fill.
int SupplementalMonsterClass(int classId) {
    const sgptDataTable* table = Tables();
    if (!table || !table->pMonStatsTxt || classId < 0 ||
        static_cast<DWORD>(classId) >= table->dwMonStatsRecs ||
        !Readable(table->pMonStatsTxt + classId, sizeof(MonStatsTxt))) return -1;
    const MonStatsTxt& row = table->pMonStatsTxt[classId];
    if (!row.dwFlags.bPlaceSpawn) return classId;
    const WORD child = row.wSpawn;
    if (child >= table->dwMonStatsRecs ||
        !Readable(table->pMonStatsTxt + child, sizeof(MonStatsTxt))) return -1;
    const MonStatsTxt& offspring = table->pMonStatsTxt[child];
    return offspring.dwFlags.bEnabled && offspring.dwFlags.bKillable &&
        !offspring.dwFlags.bNPC && !offspring.dwFlags.binTown &&
        !offspring.dwFlags.bPlaceSpawn && offspring.bAlign == 0 ? child : -1;
}

// Room activation and inactive-list removal can finish on different frames.
// Only defer a read before construction, never replay a spawn or accept a
// certified hostile population as empty. Keep pinned event rooms until settled.
bool ArrivalCensusReady(int level, const json& census) {
    return census.value("ok", false) && census.value("level_id", 0) == level &&
        census.value("room_catalog_complete", false) && census.value("population_complete", false) &&
        census.contains("enemies") && census["enemies"].is_array();
}
bool DeferArrivalCensus(int level) {
    if (level == 20 || ++zoneSlots[level].pendingCensuses > 50) return false;
    runEncounters[level] = 0;
    runPopulationReady[level] = false;
    return true;
}
// Use the first two supplemental slots before adding any bodies over the floor.
unsigned PlanArenaFill(ServerMonsters::Request& pack, int absoluteDepth, int classId,
    unsigned livingHostiles, unsigned requiredHostiles,
    std::optional<bool> leader, std::optional<bool> escort) {
    const unsigned missing = RoguelikeProgression::MissingMobPackMembers(livingHostiles, requiredHostiles);
    const bool fortified = leader.value_or(absoluteDepth >= 40);
    const bool champion = escort.value_or(fortified && absoluteDepth >= 60);
    if (!fortified && !champion) return missing;
    using Rank = ServerMonsters::Rank;
    pack.fortifiedPack = true;
    if (fortified) pack.enemies.push_back({classId, -1, Rank::Unique, 1});
    pack.enemies.push_back({classId, -1, champion ? Rank::Champion : Rank::Normal, 1});
    return (std::max)(missing, static_cast<unsigned>(pack.enemies.size()));
}
json EnsureArenaEncounter(void* game, UnitAny* player, int level,
    const std::array<int, 4>& monsterClasses, unsigned monsterClassCount,
    int monsterLevel, unsigned requiredHostiles, ZoneSlot* ordinary = nullptr) {
    if (!monsterClassCount || monsterClassCount > monsterClasses.size())
        return Failure("arena encounter roster is empty or oversized");
    for (unsigned index = 0; index < monsterClassCount; ++index) {
        if (monsterClasses[index] < 0 || monsterClasses[index] > 32767)
            return Failure("arena encounter roster contains an invalid class");
        for (unsigned previous = 0; previous < index; ++previous)
            if (monsterClasses[previous] == monsterClasses[index])
                return Failure("arena encounter roster contains duplicate classes");
    }
    ServerMonsters::Request inspect;
    inspect.operation = ServerMonsters::Operation::Area;
    json census = ServerMonsters::Execute(game, player, inspect);
    if (!ArrivalCensusReady(level, census)) {
        if (DeferArrivalCensus(level))
            return {{"ok", true}, {"status", "awaiting_native_population"}};
        return Failure("arena population cannot be certified after arrival: " +
            census.value("population_error", census.value("error", std::string("incomplete census"))));
    }
    const int inactiveHostiles = census.value("inactive_hostile_alive_count", -1);
    if (inactiveHostiles < 0)
        return Failure("arena inactive population count unavailable");
    unsigned livingHostiles = static_cast<unsigned>(inactiveHostiles);
    for (const auto& monster : census["enemies"])
        if (!monster.value("dead", false)) ++livingHostiles;
    // A retired layout keeps its initialized rooms, but not its monsters.
    // Only repopulate a certified empty visit, before creating any extra packs.
    if (ordinary && ordinary->recycledCombat) {
        ordinary->recycledCombat = false;
        if (!livingHostiles) {
            std::string error;
            if (!ServerMonsters::PopulateLevelRooms(game, player, level, error, true))
                return Failure("recycled monster population unavailable: " + error);
            return EnsureArenaEncounter(game, player, level, monsterClasses,
                monsterClassCount, monsterLevel, requiredHostiles, ordinary);
        }
    }
    ServerMonsters::Request pack;
    auto option = [&](const char* key) -> std::optional<bool> {
        if (ordinary && ordinary->encounter.contains(key)) return ordinary->encounter[key].get<bool>();
        return std::nullopt;
    };
    const unsigned toSpawn = PlanArenaFill(pack, ordinary ? ordinary->absoluteDepth : 0,
        monsterClasses[0], livingHostiles, requiredHostiles, option("fortified"), option("champion"));
    if (!toSpawn)
        return {{"ok", true}, {"status", "natural_population"},
            {"living_hostiles", livingHostiles}};
    std::array<int, 4> seedClasses{};
    for (unsigned i = 0; i < monsterClassCount; ++i) {
        seedClasses[i] = SupplementalMonsterClass(monsterClasses[i]);
        if (seedClasses[i] < 0) return Failure("arena pack has no valid supplemental monster class");
    }
    unsigned seeded = 0;
    pack.encounterLevel = monsterLevel;
    if (pack.fortifiedPack) {
        for (auto& enemy : pack.enemies) enemy.classId = seedClasses[0];
        json spawned = ServerMonsters::Execute(game, player, pack);
        if (!spawned.value("ok", false) || !spawned.value("group_observation_complete", false) ||
            spawned.value("spawned_count", 0u) != pack.enemies.size() || !runError.empty())
            return {{"ok", false}, {"status", "fortified_pack_failed"}, {"detail", std::move(spawned)}};
        ordinary->fortifiedPack = std::move(spawned["enemies"]);
        seeded = static_cast<unsigned>(pack.enemies.size());
    }
    if (seeded < toSpawn) {
        pack.fortifiedPack = false;
        pack.enemies.resize(1);
        pack.enemies[0] = ServerMonsters::Enemy{seedClasses[0], -1, ServerMonsters::Rank::Normal, 1};
    }
    unsigned nextClass = seeded ? 1 : 0; // The pair used the first class together.
    for (unsigned i = seeded; i < toSpawn; ++i) {
        pack.enemies[0].classId = seedClasses[nextClass++ % monsterClassCount];
        const json result = ServerMonsters::Execute(game, player, pack);
        if (!result.value("ok", false) ||
            result.value("spawned_count", 0) != 1 ||
            !result.value("group_observation_complete", false) ||
            !result.contains("enemies") || !result["enemies"].is_array() ||
            result["enemies"].size() != 1)
            return {{"ok", false}, {"status", "seed_failed"}, {"detail", result}};
    }
    const char* status = livingHostiles ?
        "population_augmented" : "empty_arena_seeded";
    return {{"ok", true}, {"status", status},
        {"living_hostiles_before_spawn", livingHostiles}, {"spawned_count", toSpawn}};
}
json EnsureArenaEncounter(void* game, UnitAny* player, int level, int classId,
    int monsterLevel, unsigned requiredHostiles = RoguelikeProgression::minimumMobPackSize) {
    std::array<int, 4> monsterClasses{};
    monsterClasses[0] = classId;
    return EnsureArenaEncounter(game, player, level, monsterClasses, 1,
        monsterLevel, requiredHostiles);
}
// Never retry a partially executed spawn. Settle the actual room instead, even
// if it is already empty and will not produce a kill callback.
json DegradeEncounter(int level, json result) {
    if (!runError.empty()) {
        runEncounters[level] = 3;
        return result; // Keep integrity errors terminal.
    }
    runEncounterWarning = result.value("error",
        result.value("status", std::string("encounter setup failed")));
    if (result.contains("detail"))
        runEncounterWarning += ": " + result["detail"].value("error", std::string{});
    runEncounters[level] = kEncounterDegraded;
    runClearRetry.store(true, std::memory_order_release);
    return result;
}

json CompleteStarterEncounter(void* game, UnitAny* player) {
    if (runCleared[20] || !runPopulationReady[20] ||
        !PortalArea(player, 20) || runEncounters[20])
        return {{"ok", true}, {"status", "awaiting_native_population"}};
    AbyssTelemetry::Arrive(20);
    sgptDataTable* table = *p_D2COMMON_sgptDataTable;
    if (!table || !table->pLevelsTxt || table->dwLevelsRecs <= 20 ||
        table->pLevelsTxt[20].wLevelNo != 20 ||
        (table->pLevelsTxt[20].dwNumMon & 0xff) != 1 ||
        table->pLevelsTxt[20].wMonLvl[0] != 1) {
        runEncounters[20] = 3;
        runError = "authored first-zone monster pool changed";
        return Failure(runError);
    }
    // Keep the authored one-Zombie intro; generated arenas use the pack default.
    json result = EnsureArenaEncounter(game, player, 20,
        table->pLevelsTxt[20].wMon[0], table->pLevelsTxt[20].wMonLvl[0], 1);
    if (!result.value("ok", false)) return DegradeEncounter(20, std::move(result));
    runEncounters[20] = result.value("status", "") == "natural_population" ? 1 : 2;
    // A disappearing victim can lose its room before the death callback.
    // Poll only after witnessing a live population or a successful spawn.
    runClearRetry.store(true, std::memory_order_release);
    return result;
}
unsigned ExtraBossCount(const RoguelikeAffixes::Roll& roll) {
    unsigned count = 0;
    for (unsigned i = 0; i < roll.statCount; ++i)
        if (roll.stats[i].category == 2005 && roll.stats[i].mapStat == 498 &&
            roll.stats[i].value > 0)
            count += static_cast<unsigned>(roll.stats[i].value);
    return count;
}
bool BossRosterMatches(const json& result, const std::vector<ServerMonsters::Enemy>& expected) {
    if (!result.value("ok", false) || !result.value("group_observation_complete", false) ||
        result.value("spawned_count", 0u) != expected.size() ||
        !result.contains("enemies") || !result["enemies"].is_array() ||
        result["enemies"].size() != expected.size()) return false;
    for (std::size_t i = 0; i < expected.size(); ++i) {
        const auto& unit = result["enemies"][i];
        if (unit.value("class_id", -1) != expected[i].classId ||
            (expected[i].superuniqueId >= 0 &&
             unit.value("superunique_id", json(nullptr)) != expected[i].superuniqueId))
            return false;
    }
    return true;
}
const char* RegisterBossDamageSources(void* game, const json& result, int encounterLevel) {
    const sgptDataTable* table = Tables();
    if (!table || !table->pMonStatsTxt) return "boss level table unavailable";
    // Only publish the new range after the whole server census is authenticated.
    auto& sources = runBossDamageSources;
    unsigned count = 0;
    for (const char* group : {"enemies", "additional_enemies"}) {
        if (!result.contains(group) || !result[group].is_array())
            return "boss group census incomplete";
        for (const json& unit : result[group]) {
            const int classId = unit.value("class_id", -1);
            const DWORD id = unit.value("id", DWORD{0});
            if (!id || classId < 0 || static_cast<DWORD>(classId) >= table->dwMonStatsRecs ||
                !unit.contains("attributes") || unit["attributes"].value("level", 0) != encounterLevel ||
                count == sources.size())
                return "boss damage owner registry incomplete";
            const int nativeLevel = table->pMonStatsTxt[classId].wLevel;
            if (nativeLevel < 1) return "boss native level unavailable";
            UnitAny* owner = FindServerMonster(game, id);
            if (!owner || owner->dwTxtFileNo != static_cast<DWORD>(classId))
                return "boss damage owner unit could not be authenticated";
            for (unsigned i = 0; i < count; ++i)
                if (sources[i].id == id) return "duplicate boss group unit identity";
            sources[count++] = {id, owner, static_cast<WORD>(nativeLevel)};
        }
    }
    if (!count) return "boss population has no damage owners";
    runBossDamageCount = count;
    return nullptr;
}
#include "RoguelikeUberArena.inc"
json SpawnBossEncounter(void* game, UnitAny* player, int level, const ZoneSlot& zone) {
    ServerMonsters::Request inspect;
    inspect.operation = ServerMonsters::Operation::Area;
    json before = ServerMonsters::Execute(game, player, inspect);
    const bool ready = ArrivalCensusReady(level, before);
    if (!ready && DeferArrivalCensus(level))
        return {{"ok", true}, {"status", "awaiting_native_population"}};
    if (!ready || before.value("inactive_hostile_alive_count", -1) != 0 || !before["enemies"].empty())
        return Failure("boss arena is not an empty certified native population");
    const auto formation = zone.bossFormation;
    const int boss = zone.selectedClassId;
    auto& defeats = runBossDefeats[level];
    if (boss < 0 || boss >= 32768 || zone.bossSuperuniqueId < -1 || defeats.Spawned() ||
        !RoguelikeBosses::ValidFormation(formation, zone.absoluteDepth, boss, zone.bossSuperuniqueId))
        return Failure("invalid procedural boss roster");
    const auto roster = RoguelikeBosses::Roster(boss, formation);
    if (formation.Extras() && !zone.testOnly) {
        const auto* table = Tables();
        const int playerLevel = MarketCharacterLevel();
        for (const int id : roster) {
            if (id < 0) break;
            if (!table || !table->pMonStatsTxt || static_cast<DWORD>(id) >= table->dwMonStatsRecs ||
                !RoguelikeBosses::EligibleCandidate(table->pMonStatsTxt[id].wLevel,
                    zone.depth, playerLevel, id, "", true))
                return Failure("ineligible act boss formation");
        }
    }
    ServerMonsters::Request spawn;
    spawn.operation = ServerMonsters::Operation::Spawn;
    spawn.encounterLevel = zoneSlots[level].configuredRow.wMonLvl[0];
    spawn.bossEncounter = true;
    for (unsigned i = 0; i < roster.size() && roster[i] >= 0; ++i) {
        spawn.enemies.push_back(ServerMonsters::Enemy{roster[i],
            i == 0 ? zone.bossSuperuniqueId : -1, ServerMonsters::Rank::Normal, 1});
    }
    json result = ServerMonsters::Execute(game, player, spawn);
    if (!BossRosterMatches(result, spawn.enemies))
        return {{"ok", false}, {"status", "boss_spawn_uncertain"}, {"detail", result}};
    if (const char* error = RegisterBossDamageSources(game, result, spawn.encounterLevel))
        return Failure(error);
    for (const auto& enemy : result["enemies"])
        if (!defeats.Append(enemy.value("id", DWORD{0}))) return Failure("invalid boss identity");
    runBossUnit[level] = defeats.ids[0];
    runClearRetry.store(true, std::memory_order_release);
    return {{"ok", true}, {"status", "boss_population"},
        {"boss", result["enemies"][0]}, {"spawn", result}};
}
// An act boss can kill its partner through a native death sweep, without a
// second combat callback. Absence from the room is never a death witness.
void RecoverBossDeaths(void* game, int level) {
    auto& defeats = runBossDefeats[level];
    for (unsigned i = 0; i < defeats.Spawned(); ++i) {
        if (defeats.defeated & (1u << i)) continue;
        const DWORD id = defeats.ids[i];
        UnitAny* boss = FindServerMonster(game, id);
        if (!boss || boss->dwMode != NPC_MODE_DEAD) continue;
        for (unsigned j = 0; j < runBossDamageCount; ++j) {
            const auto& source = runBossDamageSources[j];
            if (source.id != id || source.unit != boss) continue;
            if (ServerSpawns::RecordBossDefeat(game, boss, level) &&
                zoneSlots[level].bossFormation.Extras() && defeats.Complete(zoneSlots[level].bossFormation))
                ServerSpawns::AwardRecoveredFinale(game, boss, level);
            break;
        }
    }
}
json CreateSanctuaryEvent(void* game, UnitAny* player, int level,
    const ZoneSlot& zone, const RunLayout& layout) {
    json well = CreateZoneShrine(game, layout.portalRoom,
        kSanctuaryWellClass, 0, layout.actors[0]);
    if (!well.value("ok", false)) return well;
    json others = json::array();
    const BYTE second = zone.secondOtherShrine >= 6 && zone.secondOtherShrine <= 15 ?
        zone.secondOtherShrine : (zone.otherShrine == 6 ? 7 : 6);
    const BYTE types[] = {15, 14, 12, zone.otherShrine, second};
    for (unsigned index = 0; index < 5; ++index) {
        json shrine = CreateZoneShrine(game, layout.portalRoom, 2, types[index],
            layout.actors[index + 2]);
        if (!shrine.value("ok", false)) return shrine;
        others.push_back(std::move(shrine));
    }
    json event = well;
    if (!runChestSettled[level][0]) {
        json chest = CreateZoneChest(game, player, layout.actors[1], layout.portalRoom);
        if (!chest.value("ok", false)) return chest;
        runChestIds[level][0] = chest["object_id"].get<DWORD>();
        event["chest"] = std::move(chest);
    }
    runShrineIds[level][0] = well["object_id"].get<DWORD>();
    for (unsigned i = 0; i < 5; ++i)
        runShrineIds[level][i + 1] = others[i]["object_id"].get<DWORD>();
    event["status"] = "shrines_spawned";
    event["well"] = std::move(well);
    event["other"] = others[0];
    event["others"] = std::move(others);
    return event;
}

// S14 NPC trade records are keyed by class, including vendors from other acts.
// Use the same lookup and cleanup as BF810 (native trade open), before spawning
// new Market actors, so reopening a shop does not restock it.
void* marketRecordNative = nullptr;
void* marketRefreshNative = nullptr;
void* marketNpcLookupNative = nullptr;
__declspec(naked) BYTE* __stdcall MarketTradeRecord(void*, int) {
    __asm {
        push esi
        sub esp, 4
        mov ecx, [esp + 12]
        mov esi, [esp + 16]
        mov eax, esp
        call dword ptr [marketRecordNative]
        add esp, 4
        pop esi
        ret 8
    }
}
__declspec(naked) UnitAny* __stdcall CachedMarketNpc(void*, DWORD) {
    __asm {
        mov ecx, [esp + 4]
        mov edx, [esp + 8]
        mov eax, 1
        call dword ptr [marketNpcLookupNative]
        ret 8
    }
}
__declspec(naked) void __stdcall ResetMarketTradeRecord(void*, BYTE*, UnitAny*) {
    __asm {
        push esi
        push edi
        mov edi, [esp + 12]
        mov esi, [esp + 16]
        push dword ptr [esp + 20]
        call dword ptr [marketRefreshNative]
        pop edi
        pop esi
        ret 12
    }
}
bool RefreshMarketInventory(void* game, const std::array<int, 4>& classes) {
    auto* image = reinterpret_cast<BYTE*>(GetModuleHandleA("D2Game.dll"));
    if (!image) return false;
    const BYTE recordCode[] = {0x8b,0x91,0x24,0x1d,0x00,0x00,0x8b,0x52,0x04};
    const BYTE refreshCode[] = {0x55,0x8b,0x6c,0x24,0x08,0x56,0x8b,0xc7,0xe8,0x83,0xfe,0xff,0xff};
    const BYTE lookupCode[] = {0x85,0xc9,0x75,0x1f,0x68,0xd3,0x02,0x00,0x00};
    const auto matches = [image](DWORD rva, const auto& bytes) {
        return Readable(image + rva, sizeof(bytes)) &&
            !memcmp(image + rva, bytes, sizeof(bytes));
    };
    if (!matches(0x8F5C0, recordCode) || !matches(0x902E0, refreshCode) ||
        !matches(0xE03A0, lookupCode))
        return false;
    marketRecordNative = image + 0x8F5C0;
    marketRefreshNative = image + 0x902E0;
    marketNpcLookupNative = image + 0xE03A0;
    constexpr unsigned inventoryOffset = 4, stockReady = 0x20,
        refreshPending = 0x27, lastNpcId = 0x40;
    std::array<BYTE*, 3> records{};
    std::array<UnitAny*, 3> previousNpcs{};
    for (unsigned i = 0; i < records.size(); ++i) {
        BYTE* record = MarketTradeRecord(game, classes[i]);
        if (!Readable(record, 0x44)) return false;
        if (!record[stockReady]) continue;
        Inventory* inventory = *reinterpret_cast<Inventory**>(record + inventoryOffset);
        if (!Readable(inventory, sizeof(Inventory))) return false;
        UnitAny* oldNpc = CachedMarketNpc(game, *reinterpret_cast<DWORD*>(record + lastNpcId));
        if (Readable(oldNpc, sizeof(UnitAny)) && oldNpc->pInventory == inventory &&
            oldNpc->dwTxtFileNo == static_cast<DWORD>(classes[i]))
            previousNpcs[i] = oldNpc;
        records[i] = record;
    }
    for (unsigned i = 0; i < records.size(); ++i) {
        if (!records[i]) continue;
        ResetMarketTradeRecord(game, records[i], previousNpcs[i]);
        records[i][refreshPending] = 0;
    }
    return true;
}

#include "RoguelikeUberSources.inc"
#include "RoguelikeUrnChampions.inc"
#include "RoguelikeArmoryLoot.inc"
#include "RoguelikeArmoryRacks.inc"
#include "RoguelikeImbueItem.inc"
#include "RoguelikeImbueAltar.inc"
#include "RoguelikeEvilUrns.inc"
#include "RoguelikeMalus.inc"
#include "RoguelikeTreasureFallen.inc"

json CreateForgeEvent(void* game, UnitAny* player, int level,
    ZoneSlot& zone, const RunLayout& layout) {
    if (!zone.forgeCount || zone.forgeCount > 3) {
        runEncounters[level] = 3;
        runError = "Forge outcome set is empty or oversized";
        return Failure(runError);
    }
    if (zone.forgeSelection >= 0) {
        std::string reconcileError;
        if (!ReconcileForgeAward(game, player, zone, reconcileError)) {
            runEncounters[level] = 3;
            runError = reconcileError;
            return Failure(runError);
        }
        return {{"ok", true}, {"status", "forge_selection_restored"},
            {"objects", json::array()}};
    }
    json event = {{"ok", true}, {"status", "forge_objects_spawned"},
        {"objects", json::array()}};
    for (unsigned index = 0; index < zone.forgeCount; ++index) {
        const unsigned effect = zone.forgeEffects[index];
        json object = CreateForgeObject(game, player,
            layout.actors[index], effect, level, layout.actorRooms[index]);
        event["objects"].push_back(object);
        if (!object.value("ok", false)) {
            event["ok"] = false;
            event["status"] = "partial_forge_event";
            const bool rollbackComplete =
                RollbackForgeObjects(game, player, level, index);
            if (object.value("cleanup_uncertain", false) || !rollbackComplete)
                event["cleanup_uncertain"] = true;
            break;
        }
        zoneSlots[level].forgeObjectIds[index] =
            object["object_id"].get<DWORD>();
    }
    return event;
}

bool OfferNonCombatExits(void* game, int level, const ZoneSlot& zone,
    const RunLayout& layout) {
    const bool forge = zone.kind == Pending::ZoneKind::Forge;
    if (forge) {
        if (!RoguelikeProgression::ForgeChoiceReopensPortals(
                zone.forgeSelection, zone.forgeTokenDropped)) return false;
    } else if (zone.testOnly && !RequiresThreeExits(zone.kind)) {
        return false;
    }
    ServerSpawns::OfferChoices(game, level, forge ? nullptr : &layout);
    return runError.empty();
}
bool PlanNonCombatLayout(UnitAny* player, int level, const ZoneSlot& zone, RunLayout& layout) {
    Room1* room = D2COMMON_GetRoomFromUnit(player);
    using Kind = Pending::ZoneKind;
    switch (zone.kind) {
    case Kind::Merchant: return PlanRunLayout(room, player, 4, layout, false);
    case Kind::Shrine:
        if (zone.smallPreset)
            return PlanSummitContainers(room, player, level, layout, 7, [](unsigned i, int step) {
                if (i < 2) return RunTile{i ? -2 : 2, i ? 2 : -2};
                const auto tile = RoguelikeSummitGeometry::kContainerRings[4 - step][i - 2];
                return RunTile{tile.x, tile.y};
            });
        return PlanSanctuaryLayout(room, player, layout);
    case Kind::Forge:
        // A settled altar restores its award and exits, never the three
        // lecterns. Their exact tiles can be occupied on the next visit.
        return RoguelikeProgression::ForgeChoiceReopensPortals(
            zone.forgeSelection, zone.forgeTokenDropped) ||
            PlanSummitForgeLayout(room, player, level, zone.forgeCount, layout);
    case Kind::Armory: return PlanArmoryLayout(room, player, level, layout);
    case Kind::Chest:
    case Kind::EvilUrns:
        static_assert(RoguelikeSummitGeometry::ContainerRing{}.size() == RoguelikeLoot::kTreasureChests);
        static_assert(RoguelikeSummitGeometry::ContainerRing{}.size() == std::tuple_size_v<decltype(zone.urnIds)>);
        return PlanSummitContainers(room, player, level, layout, RoguelikeSummitGeometry::ContainerRing{}.size(),
            [](unsigned i, int step) {
                const auto& rings = RoguelikeSummitGeometry::kContainerRings;
                const auto offset = rings[4 - step][i];
                return RunTile{offset.x, offset.y};
            });
    case Kind::Malus: return true; // CreateMalusEvent plans around the Smith's native AutoPos landing.
    case Kind::TreasureFallen: return PlanTreasureFallenLayout(room, player, level, layout);
    case Kind::Imbue: return PlanSummitContainers(room, player, level, layout, 1,
        [](unsigned, int) {
            constexpr auto forge = RoguelikeSummitGeometry::kHellforgeOffset;
            return RunTile{forge.x, forge.y};
        });
    default: return false;
    }
}
json CompleteNonCombatZone(void* game, UnitAny* player, int level,
    ZoneSlot& zone) {
    if (zone.kind == Pending::ZoneKind::Forge && !zone.forgeCount &&
        zone.forgeSelection < 0) {
        const DWORD frame = *reinterpret_cast<const DWORD*>(
            reinterpret_cast<const BYTE*>(game) + 0xA8);
        const unsigned seed = zone.testOnly ?
            static_cast<unsigned>(runActiveSerial ^ player->dwUnitId ^
                (level * 2654435761u)) :
            GetTickCount() ^ frame ^ (level * 2654435761u);
        std::minstd_rand random(seed ? seed : 1);
        Pending::Zone offer{};
        std::string error;
        if (!PrepareForgeOffer(player, random, offer, error)) {
            runEncounters[level] = 3;
            runError = error.empty() ?
                "Forge has no eligible Tome upgrades" : error;
            AppendForgeLeaseReleaseError(zone, runError);
            return Failure(runError);
        }
        zone.forgeEffects = offer.forgeEffects;
        zone.forgeCount = offer.forgeCount;
        zone.forgeSelection = -1;
        zone.forgeTokenDropped = false;
        zone.forgeTokenId = 0;
    }
    ServerMonsters::Request inspect;
    inspect.operation = ServerMonsters::Operation::Area;
    json census = ServerMonsters::Execute(game, player, inspect);
    const bool ready = ArrivalCensusReady(level, census);
    if (!ready && DeferArrivalCensus(level))
        return {{"ok", true}, {"status", "awaiting_native_population"}};
    if (!ready || census.value("inactive_hostile_alive_count", -1) != 0 || !census["enemies"].empty()) {
        runEncounters[level] = 3;
        runError = "noncombat area has uncertified or hostile native population";
        if (zone.summitRoomLeaseCount) AppendForgeLeaseReleaseError(zone, runError);
        return Failure(runError);
    }
    RunLayout layout{};
    if (!PlanNonCombatLayout(player, level, zone, layout)) {
        if (zone.kind == Pending::ZoneKind::Shrine ||
            zone.kind == Pending::ZoneKind::Merchant || SummitEvent(zone.kind)) {
            runEncounters[level] = 3;
            runError = "no reachable space for the complete noncombat event";
            if (zone.summitRoomLeaseCount) AppendForgeLeaseReleaseError(zone, runError);
            return Failure(runError);
        }
        runEncounters[level] = kEncounterDegraded;
        runEncounterWarning = "no spacious, reachable event and choice layout";
        runCleared[level] = true; // No event object was created; the census already proved empty.
        if (!zone.testOnly) ServerSpawns::OfferChoices(game, level);
        return {{"ok", true}, {"status", "event_layout_skipped"}};
    }
    json event;
    if (zone.kind == Pending::ZoneKind::Merchant) {
        event = {{"ok", true}, {"status", "market_spawned"},
            {"merchants", json::array()}};
        std::array<MerchantQuality::Merchant, 3> roles{};
        if (!SelectMarketRoles(game, zone, roles)) {
            runEncounters[level] = 3;
            runError = "native market role selection failed";
            return Failure(runError);
        }
        std::array<int, 4> classes{};
        for (unsigned i = 0; i < roles.size(); ++i) {
            classes[i] = MerchantQuality::NpcClassForMerchant(roles[i]);
            if (classes[i] < 0) {
                runEncounters[level] = 3;
                runError = "merchant role has no authenticated NPC class";
                return Failure(runError);
            }
        }
        classes[3] = MerchantQuality::NpcClassForMerchant(
            MerchantQuality::Merchant::Kashya);
        if (!RefreshMarketInventory(game, classes)) {
            runEncounters[level] = 3;
            runError = "native market inventory refresh unavailable";
            return Failure(runError);
        }
        essenceQuoteId.store(0, std::memory_order_release);
        UberMarket::Clear();
        gheedQuotes.Clear();
        ClearStarterQuotes();
        const unsigned essenceActor = classes[0] == RoguelikeGheed::kVendor ? 2 : 1;
        // Kashya remains the fixed fourth, hireling-only actor.
        unsigned actorIndex = 0;
        for (int classId : classes) {
            const RunTile& tile = layout.actors[actorIndex++];
            json merchant = ServerMonsters::SpawnEventNpc(
                game, player, classId, tile.x, tile.y);
            event["merchants"].push_back(merchant);
            if (!merchant.value("ok", false)) {
                event["ok"] = false;
                event["status"] = "partial_market_event";
                break;
            }
            if (actorIndex == essenceActor && !zone.uberOffer.sold) {
                zone.uberOffer.npcId = merchant["unit_id"].get<DWORD>();
                zone.uberOffer.code = UberMarket::Choice(runCharacterName, level, zone.absoluteDepth);
            }
            if (actorIndex == essenceActor && !zone.essenceOffer.stocked &&
                zone.absoluteDepth >= RoguelikeBosses::ActBossMinimum(156)) {
                auto random = RoguelikeEssences::Random(runCharacterName, level, zone.absoluteDepth, 0);
                if (random() % 100 < 10) {
                    zone.essenceOffer.npcId = merchant["unit_id"].get<DWORD>();
                    zone.essenceOffer.index = RoguelikeEssences::MarketChoice(
                        OwnedEssences(player), random());
                }
            }
        }
    } else if (zone.kind == Pending::ZoneKind::Chest) {
        event = {{"ok", true}, {"status", "chests_spawned"},
            {"chests", json::array()}};
        for (unsigned i = 0; i < layout.actorCount; ++i) {
            const RunTile& tile = layout.actors[i];
            json chest = CreateZoneChest(game, player, tile, layout.actorRooms[i]);
            event["chests"].push_back(chest);
            if (!chest.value("ok", false)) {
                event["ok"] = false;
                event["status"] = "partial_chest_event";
                break;
            }
        }
    } else if (zone.kind == Pending::ZoneKind::Forge) {
        event = CreateForgeEvent(game, player, level, zone, layout);
    } else if (zone.kind == Pending::ZoneKind::Imbue) {
        event = CreateImbueEvent(game, player, level, zone, layout);
    } else if (zone.kind == Pending::ZoneKind::Malus) {
        event = CreateMalusEvent(game, player, level, zone, layout);
    } else if (zone.kind == Pending::ZoneKind::TreasureFallen) {
        event = CreateTreasureFallenEvent(game, player, level, zone, layout);
        if (event.value("ok", false)) fallenPulseLevel.store(level, std::memory_order_release);
    } else if (zone.kind == Pending::ZoneKind::Armory) {
        event = CreateArmoryEvent(game, player, level, zone, layout);
    } else if (zone.kind == Pending::ZoneKind::EvilUrns) {
        event = CreateEvilUrnsEvent(game, player, level, zone, layout);
    } else if (zone.kind == Pending::ZoneKind::Shrine) {
        event = CreateSanctuaryEvent(game, player, level, zone, layout);
    }
    if (!event.value("ok", false)) {
        runEncounters[level] = 3;
        runError = event.value("cleanup_uncertain", false) ?
            "event object rollback is uncertain" :
            "noncombat event creation uncertain";
        if (zone.summitRoomLeaseCount && !event.value("cleanup_uncertain", false)) {
            AppendForgeLeaseReleaseError(zone, runError);
        }
        return event;
    }
    if (zone.kind == Pending::ZoneKind::Chest) {
        if (event["chests"].size() != runChestIds[level].size()) {
            runEncounters[level] = 3;
            runError = "treasure chest identity ledger incomplete";
            return Failure(runError);
        }
        for (unsigned i = 0; i < runChestIds[level].size(); ++i)
            runChestIds[level][i] = event["chests"][i]["object_id"].get<DWORD>();
    }
    runEncounters[level] = 2;
    runCleared[level] = true; // Entry progress, never a kill-certified bonus level.
    if (!runResume.active) AbyssTelemetry::Outcome(AbyssTelemetry::EventReady);
    if (zone.kind == Pending::ZoneKind::Merchant)
        marketSaleLimit.store(MarketSaleLimit(zone.depth), std::memory_order_release);
    event["choices_open"] = OfferNonCombatExits(game, level, zone, layout);
    return event;
}
bool InitializeZoneLoot(void* game, UnitAny* player, int level,
    ZoneSlot& zone, unsigned naturalHostiles, unsigned extraBosses) {
    if (zone.lootScaleBP) return true; // Keep the original budget on resume.
    unsigned population = naturalHostiles;
    // Reuse the certified active + inactive census unless spawning changed it.
    // Extra bosses have an independent payout; their ordinary minions do not.
    if (!naturalHostiles || extraBosses) {
        if (ServerMonsters::QueryRoomClear(game, player, level, &population) ==
                ServerMonsters::RoomClearState::Unavailable || population <= extraBosses)
            return false;
        population -= extraBosses;
    }
    zone.lootScaleBP = RoguelikeLoot::ZoneLootScaleBP(population);
    return true;
}
// S14 D2Game +92ED0 (MonEquip) calls +AFCE0 with EDI=monster, EAX=kit
// record, stack=(game, ilvl, quality), RET 0C. It allocates a missing
// inventory via D2Common #10387, creates and equips the item, and removes
// rejected items. Never replace the shared MonEquip table or attach by hand.
void CreateHeroPiece(const BYTE* entry, void* game, UnitAny* monster,
    DWORD code, BYTE slot, int itemLevel, int quality) {
    struct { DWORD code; BYTE slot, count; WORD padding; } piece{code, slot, 1, 0};
    __asm {
        push quality
        push itemLevel
        push game
        mov edi, monster
        lea eax, piece
        call entry
    }
}
// Restore the native base and automod, then roll private copies of the
// selected S14 rows. Never edit the affix tables, or the owner's base stats.
bool RollHireAffixes(UnitAny* item, HireConstruction& request) {
    using namespace RoguelikeInvaders;
    static const Pending emptyAffixes{};
    const auto apply = NativeAffixDispatcher();
    if (!apply || !ExactAffixes(item, emptyAffixes)) return false;
    const auto* table = D2COMMON_10492_DATATBLS_GetMagicAffixDataTables();
    const int monster = request.owner->dwTxtFileNo;
    const auto mods = HireAffixes(monster, request.piece.slot, request.depth);
    const auto total = [item]() -> int64_t {
        const auto* list = D2COMMON_GetItemPropertyList(item, 0, 0x40);
        if (!list) return 0;
        if (!ReadableStatArray(list, 256)) return -1;
        int64_t sum = 0;
        for (unsigned i = 0; i < list->wStatCount1; ++i)
            sum += static_cast<int32_t>(list->pStat[i].dwStatValue);
        return sum;
    };
    auto previous = total();
    if (previous < 0) return false;
    for (unsigned i = 0; i < HireAffixCount(request.depth, IsHero(monster)); ++i) {
        const bool suffix = i % 2 != 0;
        const auto* start = suffix ? table->pMagicSuffix : table->pMagicPrefix;
        const auto* end = suffix ? table->pMagicPrefix : table->pAutoMagic;
        const int id = mods.rows[i];
        if (id <= 0 || id > end - start || !Readable(start + id - 1, sizeof(AutoMagicTxt)))
            return false;
        AutoMagicTxt row = start[id - 1];
        if (!row.wSpawnable || !row.nRare || !row.bFrequency || row.dwLevel > item->pItemData->dwItemLevel)
            return false;
        for (auto& mod : row.hMods) {
            if (mod.dwProp == 0xffffffff) break;
            if (mod.dwMin < 0 || mod.dwMax < mod.dwMin || mod.dwMax > 1000) return false;
            mod.dwMin = HireRollFloor(mod.dwMin, mod.dwMax, request.depth);
        }
        // All selected properties are positive and additive, including the
        // second enhanced damage and attack rating rolls on physical weapons.
        apply(0, nullptr, item, &row, 0, 0);
        const auto value = total();
        if (value <= previous) return false;
        previous = value;
        const WORD actual = static_cast<WORD>(start - table->pMagicAffixTxt + id);
        (suffix ? item->pItemData->wSuffix : item->pItemData->wPrefix)[i / 2] = actual;
        request.affixes[i] = actual;
    }
    return true;
}

// S14 D2Game +1092D (native item duplication) calls +D4A70 with
// EAX=filler GUID, stack=(game,parent,parent GUID,error,0,1,0,0), RET 20h.
// Use this server-only path before equip, without touching a player cursor.
int SocketHireRune(const BYTE* entry, void* game, UnitAny* parent, DWORD target, DWORD rune) {
    int error = 0, placed = 0;
    __asm {
        push 0
        push 0
        push 1
        push 0
        lea ecx, error
        push ecx
        push target
        push parent
        push game
        mov eax, rune
        call entry
        mov placed, eax
    }
    return placed && !error;
}
const RunesTxt* HireWord(const RoguelikeInvaders::HeroPiece& piece) {
    const int* count = D2COMMON_GetRunesTxtRecords();
    if (!Readable(count, sizeof(int)) || piece.row <= 0 || piece.row >= *count) return nullptr;
    const auto* row = D2COMMON_GetRunesTxt(piece.row);
    if (!Readable(row, sizeof(RunesTxt)) || !row->bComplete || row->bServer ||
        strncmp(row->szRuneName, piece.name, sizeof(row->szRuneName))) return nullptr;
    for (unsigned i = 0; i < 6; ++i)
        if ((static_cast<int>(row->dwRune[i]) > 0) != (i < piece.sockets)) return nullptr;
    return row;
}
bool FillHireWord(void* game, UnitAny* item, const Drop& source,
    const RoguelikeInvaders::HeroPiece& piece) {
    const auto* image = reinterpret_cast<const BYTE*>(GetModuleHandleA("D2Game.dll"));
    if (!image || !setNativeItemStat || !(item->pItemData->dwFlags & ITEM_HASSOCKETS) ||
        D2COMMON_GetMaxSockets(item) < piece.sockets) return false;
    const BYTE* entry = image + 0xD4A70;
    static constexpr BYTE start[] = {0x53,0x55,0x8b,0x6c,0x24,0x14,0x56,0x8b,0x74,0x24,0x10,0x85,0xf6,0x8b,0xd8};
    static constexpr BYTE update[] = {0x6a,0x00,0x57,0x53,0xe8,0x92,0x5c,0xf3,0xff};
    static constexpr BYTE success[] = {0x5f,0x5e,0x5d,0xb8,1,0,0,0,0x5b,0xc2,0x20,0};
    if (!Readable(entry, 0x294) || memcmp(entry, start, sizeof(start)) ||
        memcmp(entry + 0x211, update, sizeof(update)) ||
        memcmp(entry + 0x288, success, sizeof(success))) return false;
    const auto* row = HireWord(piece);
    if (!row) return false;
    setNativeItemStat(item, STAT_SOCKETS, piece.sockets, 0);
    if (D2COMMON_GetUnitStat(item, STAT_SOCKETS, 0) != piece.sockets) return false;
    D2COMMON_SetItemFlag(item, ITEM_IDENTIFIED, TRUE);
    Drop rune{};
    rune.game = game;
    rune.unit = source.unit;
    rune.level = source.level;
    rune.format = source.format;
    rune.initFlags = 1;
    rune.spawnType = ITEM_MODE_ON_CURSOR;
    rune.quality = 2;
    rune.generationFlags = RoguelikeLoot::DropGenerationFlags(false);
    for (unsigned i = 0; i < piece.sockets; ++i) {
        rune.baseId = row->dwRune[i];
        const auto* base = D2COMMON_GetItemText(rune.baseId);
        if (!Readable(base, sizeof(ItemsTxt)) || !RoguelikeLoot::NativeRuneCode(base->szCode)) return false;
        UnitAny* child = originalNaturalDrop(game, &rune, 0);
        if (!child) return false;
        D2COMMON_SetItemFlag(child, ITEM_IDENTIFIED, TRUE);
        if (!SocketHireRune(entry, game, item, item->dwUnitId, child->dwUnitId)) {
            DiscardGheedItem(game, child);
            return false;
        }
    }
    return true;
}
UnitAny* BuildHirePiece(void* game, Drop* drop, int flags, HireConstruction& request) {
    const auto& piece = request.piece;
    // Apply item_aura before native equip so PD2 owns pulses and removal.
    const auto finish = [&](UnitAny* item) {
        if (item && piece.slot == 1) {
            const auto* skills = RoguelikeInvaders::SkillsFor(request.owner->dwTxtFileNo);
            if (skills && skills->aura)
                setNativeItemStat(item, 151, RoguelikeInvaders::SkillRank(request.depth), skills->aura);
        }
        return item;
    };
    if (piece.name && !piece.sockets) {
        request.stage = "named unique";
        const auto* records = Tables();
        const auto* base = D2COMMON_GetItemText(request.baseId);
        if (!createGheedUnique || !base || !GheedUniqueTable(records) ||
            static_cast<DWORD>(piece.row) >= records->dwUniqItemsRecs) return nullptr;
        const auto& row = records->pUniqueItemsTxt[piece.row];
        if (row.dwCode != base->dwcode || !(row.dwUniqueItemFlags & 1) || !row.dwRarity ||
            row.wLvl > drop->level || strncmp(row.szName, piece.name, sizeof(row.szName))) return nullptr;
        // PD2 restores the unique-spawn bit: every squad member can wear the
        // same item without consuming the player's chance to find that unique.
        return finish(createGheedUnique(game, request.owner, piece.row, drop->level, ITEM_MODE_ON_CURSOR, 0, 1));
    }
    request.stage = "cursor constructor";
    if (piece.sockets) {
        const auto* base = D2COMMON_GetItemText(request.baseId);
        if (!base || base->bgemsockets < piece.sockets) return nullptr;
        drop->force = TRUE;
        drop->flags = ITEM_HASSOCKETS | ITEM_IDENTIFIED;
        drop->maxDurability = drop->minDurability = base->bnodurability ? 0 : base->bdurability;
        drop->generationFlags = RoguelikeLoot::DropGenerationFlags(true);
        drop->seed = drop->itemSeed = RoguelikeInvaders::Mix(request.depth ^ (piece.row << 16));
    }
    UnitAny* item = originalNaturalDrop(game, drop, flags);
    if (!item) return nullptr;
    request.stage = piece.sockets ? "rune insertion" : "native affix roll";
    if (!item->pItemData || item->dwMode != ITEM_MODE_ON_CURSOR ||
        item->pItemData->dwQuality != static_cast<DWORD>(drop->quality) ||
        !(piece.sockets ? FillHireWord(game, item, *drop, piece) : RollHireAffixes(item, request))) {
        DiscardGheedItem(game, item);
        return nullptr;
    }
    request.stage = "equip";
    return finish(item);
}
bool ReadHireGear(UnitAny* item, const HireConstruction& request, json& result) {
    const auto& piece = request.piece;
    const auto* data = item->pItemData;
    if (item != request.created || !(data->dwFlags & ITEM_IDENTIFIED)) return false;
    if (piece.sockets) {
        const auto* row = HireWord(piece);
        auto* inventory = item->pInventory;
        if (!row || !(data->dwFlags & ITEM_RUNEWORD) ||
            D2COMMON_GetUnitStat(item, STAT_SOCKETS, 0) != piece.sockets ||
            !Readable(inventory, sizeof(Inventory)) || inventory->pOwner != item ||
            inventory->dwItemCount != piece.sockets || D2COMMON_ITEMS_GetRunesTxtRecordFromItem(item) != row)
            return false;
        auto* rune = inventory->pFirstItem;
        for (unsigned i = 0; i < piece.sockets; ++i) {
            if (!Readable(rune, sizeof(UnitAny)) || rune->dwType != UNIT_ITEM ||
                rune->dwMode != ITEM_MODE_SOCKETED_IN_ITEM || rune->dwTxtFileNo != row->dwRune[i] ||
                !Readable(rune->pItemData, sizeof(ItemData)) || rune->pItemData->pOwnerInventory != inventory)
                return false;
            result["runes"].push_back(rune->dwTxtFileNo);
            rune = rune->pItemData->pNextInvItem;
        }
        if (rune) return false;
        result["runeword"] = piece.name;
        result["runeword_id"] = piece.row;
    } else if (piece.name) {
        if (data->dwFileIndex != static_cast<DWORD>(piece.row)) return false;
        result["unique"] = piece.name;
        result["unique_id"] = data->dwFileIndex;
    } else {
        for (unsigned i = 0; i < 3; ++i) {
            if (data->wPrefix[i] != request.affixes[2*i] || data->wSuffix[i] != request.affixes[2*i+1])
                return false;
            if (data->wPrefix[i]) result["prefixes"].push_back(data->wPrefix[i]);
            if (data->wSuffix[i]) result["suffixes"].push_back(data->wSuffix[i]);
        }
    }
    // Expose actual server values, including layered and shifted properties.
    const auto* mods = piece.sockets ? D2COMMON_GetStateStatList(item, STATE_RUNEWORD)
                                    : D2COMMON_GetItemPropertyList(item, 0, 0x40);
    if (!ReadableStatArray(mods, 256) || !mods->wStatCount1) return false;
    for (unsigned i = 0; i < mods->wStatCount1; ++i) {
        const auto& stat = mods->pStat[i];
        result["mods"].push_back(json::array({stat.wStatIndex, stat.wSubIndex, static_cast<int32_t>(stat.dwStatValue)}));
    }
    return true;
}
// Six player items can put every elemental resistance above 100. Limit
// the equipped squad member once, before combat, so curses still work.
bool LimitHireResistances(UnitAny* monster) {
    constexpr int stats[] = {STAT_DMGREDUCTIONPCT, STAT_MAGICDMGREDUCTIONPCT,
        STAT_FIRERESIST, STAT_LIGHTNINGRESIST, STAT_COLDRESIST, STAT_POISONRESIST};
    for (int stat : stats) {
        const int current = static_cast<int>(D2COMMON_GetUnitStat(monster, stat, 0));
        const int limit = stat == STAT_DMGREDUCTIONPCT ? 75 : 85;
        if (current <= limit) continue;
        const int base = D2COMMON_GetBaseStatSigned(monster, stat, 0);
        setNativeItemStat(monster, stat, base - (current - limit), 0);
        if (D2COMMON_GetUnitStat(monster, stat, 0) != static_cast<DWORD>(limit)) return false;
    }
    return true;
}
bool EquipInvader(void* game, UnitAny* monster, int depth, json& observation) {
    using namespace RoguelikeInvaders;
    const auto* company = CompanyFor(monster->dwTxtFileNo);
    const auto kit = company ? HireGear(*company, depth) : HeroGear(monster->dwTxtFileNo, depth);
    if (!kit.level) return false;
    const BYTE* image = reinterpret_cast<const BYTE*>(GetModuleHandleA("D2Game.dll"));
    if (!image) return false;
    const BYTE* entry = image + 0xAFCE0;
    static constexpr BYTE signature[] = {0x85,0xff,0x53,0x55,0x8b,0x6c,0x24,0x0c,
        0x8b,0xd8,0x0f,0x84,0xba,0x00,0x00,0x00};
    static constexpr BYTE equip[] = {0xe8,0x4b,0x63,0x02,0x00,0x85,0xc0,0x75,0x0f};
    if (!Readable(entry, 0xcf) || memcmp(entry, signature, sizeof(signature)) ||
        memcmp(entry + 0xa0, equip, sizeof(equip))) {
        observation["gear_error"] = "unrecognized S14 monster equipment constructor";
        return false;
    }
    auto& gear = observation["gear"] = json::array();
    for (const auto& piece : kit.pieces) {
        if (!piece.code) continue;
        DWORD code = 0x20202020;
        memcpy(&code, piece.code, 3);
        int baseId = -1;
        const ItemsTxt* base = D2COMMON_GetItemTextFromItemCode(code, &baseId);
        Inventory* inventory = monster->pInventory;
        if (!Readable(base, sizeof(ItemsTxt)) || baseId < 0 || base->dwcode != code ||
            (inventory && (!Readable(inventory, sizeof(Inventory)) || inventory->pOwner != monster ||
                D2COMMON_GetItemByBodyLoc(inventory, piece.slot)))) {
            observation["gear_error"] = "invalid invader base or occupied slot";
            return false;
        }
        const int quality = piece.Quality(kit.quality);
        HireConstruction request{monster, baseId, depth, piece};
        if (depth >= 80) {
            if (base->dwultracode != code || constructingHire) {
                observation["gear_error"] = "invalid elite base or nested hireling construction";
                return false;
            }
            constructingHire = &request;
        }
        CreateHeroPiece(entry, game, monster, code, piece.slot, kit.level, quality);
        if (depth >= 80) {
            constructingHire = nullptr;
            if (!request.created) {
                observation["gear_error"] = request.stage;
                observation["failed_slot"] = piece.slot;
                return false;
            }
        }
        inventory = monster->pInventory;
        UnitAny* item = Readable(inventory, sizeof(Inventory)) && inventory->pOwner == monster
            ? D2COMMON_GetItemByBodyLoc(inventory, piece.slot) : nullptr;
        if (!Readable(item, sizeof(UnitAny)) || item->dwType != UNIT_ITEM ||
            item->dwTxtFileNo != static_cast<DWORD>(baseId) || item->dwMode != ITEM_MODE_EQUIPPED ||
            !Readable(item->pItemData, sizeof(ItemData)) || item->pItemData->pOwnerInventory != inventory ||
            item->pItemData->BodyLocation != piece.slot ||
            item->pItemData->dwQuality != static_cast<DWORD>(quality) ||
            item->pItemData->dwItemLevel != static_cast<DWORD>(kit.level)) {
            observation["gear_error"] = "native invader equipment readback failed";
            observation["failed_slot"] = piece.slot;
            return false;
        }
        gear.push_back({{"id", item->dwUnitId}, {"code", piece.code}, {"slot", piece.slot},
            {"quality", item->pItemData->dwQuality}, {"item_level", item->pItemData->dwItemLevel}});
        if (depth >= 80 && !ReadHireGear(item, request, gear.back())) {
            observation["gear_error"] = "hostile hireling modifier or identity readback failed";
            observation["failed_slot"] = piece.slot;
            return false;
        }
    }
    if (!LimitHireResistances(monster)) {
        observation["gear_error"] = "equipped hireling resistance readback failed";
        return false;
    }
    return true;
}
bool RankCompanySkills(UnitAny* unit, const RoguelikeInvaders::HireSkills& kit,
    int depth, json& observation) {
    if (!Readable(unit->pInfo, sizeof(Info))) return false;
    auto& ranks = observation["skills"] = json::array();
    for (const int id : kit.skills) {
        if (!id) break;
        Skill* skill = unit->pInfo->pFirstSkill;
        for (int steps = 0; ; ++steps) {
            if (steps >= 64 || !Readable(skill, sizeof(Skill)) ||
                !Readable(skill->pSkillInfo, sizeof(SkillsTxt))) return false;
            if (skill->pSkillInfo->wSkillId == id) break;
            skill = skill->pNextSkill;
        }
        // Only the newly constructed server unit owns this skill instance.
        // Never edit MonStats, which is shared with other encounters.
        const DWORD rank = RoguelikeInvaders::SkillRank(depth);
        skill->skillLevel = rank;
        if (D2COMMON_GetSkillLevel(unit, skill, FALSE) != rank) return false;
        ranks.push_back({{"id", id}, {"rank", rank}});
    }
    return true;
}
// Reserve each squad together. A second Nemesis is a separate request so a
// cramped room can still fit the guaranteed one. Never retry a partial spawn:
// the ordinary active + inactive census owns all actually constructed units.
void SpawnInvaders(void* game, UnitAny* player, int level, ZoneSlot& zone) {
    using namespace RoguelikeInvaders;
    if (zone.kind != Pending::ZoneKind::Monster || zone.absoluteDepth <= 50) return;
    const Plan plan = EncounterPlan(zone.absoluteDepth, player->dwTxtFileNo, level,
        zone.selectedClassId, zone.rolledDensity, zone.encounter);
    auto& report = zone.invaders;
    report = {{"absolute_depth", zone.absoluteDepth}, {"player_class", player->dwTxtFileNo},
        {"nemesis_class", plan.nemesis.id}, {"nemeses", plan.hunters},
        {"company_class", plan.company ? plan.company->monster.id : -1},
        {"reinforcement_class", plan.reinforcement ? plan.reinforcement->monster.id : -1},
        {"mercenaries", plan.mercenaries}, {"replay", zone.replayCombat},
        {"units", json::array()}, {"status", "not_rolled"}};
    if (!plan.hunters && !plan.mercenaries) return;
    zone.sourceInvaders.remaining = plan.mercenaries;
    runEncounters[level] = kEncounterBuilding;
    report["status"] = "incomplete";
    const auto* tables = Tables();
    ServerMonsters::Request request;
    request.encounterLevel = zone.configuredRow.wMonLvl[0];
    auto spawn = [&](StockClass stock, int count) {
        request.enemies.clear();
        const auto* company = CompanyFor(stock.id);
        const unsigned seed = Mix(zone.absoluteDepth) ^ Mix(level) ^ Mix(zone.rolledDensity) ^ Mix(stock.id);
        for (int i = 0; i < count; ++i) {
            const auto actor = company ? Variant(*company, seed, i) : stock;
            if (!tables || !tables->pMonStatsTxt || static_cast<DWORD>(actor.id) >= tables->dwMonStatsRecs) {
                report["error"] = "missing stock invader row";
                return false;
            }
            const auto& row = tables->pMonStatsTxt[actor.id];
            if (row.wId != actor.id || row.wBaseId != actor.id || row.wAI != actor.ai ||
                row.bAlign || !row.dwFlags.bPrimeEvil || row.dwFlags.bPlaceSpawn) {
                report["error"] = "stock invader identity changed";
                return false;
            }
            request.enemies.push_back(ServerMonsters::Enemy{actor.id, -1, ServerMonsters::Rank::Normal, 1});
        }
        const json result = ServerMonsters::Execute(game, player, request);
        bool complete = result.value("ok", false) && result.value("spawned_count", 0) == count &&
            result.value("group_observation_complete", false) && runError.empty();
        if (result.contains("enemies")) for (const auto& enemy : result["enemies"]) {
            const DWORD id = enemy["id"].get<DWORD>();
            UnitAny* unit = FindServerMonster(game, id);
            const int actor = enemy.value("class_id", -1);
            const bool hostile = unit && unit->dwTxtFileNo == static_cast<DWORD>(actor) &&
                (company ? CompanyFor(actor) == company : actor == stock.id) &&
                unit->pStats && D2COMMON_GetUnitStat(unit, STAT_ALIGNMENT, 0) == 0;
            report["units"].push_back({{"id", id}, {"class_id", enemy.value("class_id", -1)},
                {"hostile", hostile}});
            complete = complete && hostile;
            if (!hostile) continue;
            if (!zone.sourceInvaders.Register(id, actor)) complete = false;
            auto& observed = report["units"].back();
            const auto* skills = SkillsFor(actor);
            if (skills && !RankCompanySkills(unit, *skills, zone.absoluteDepth, observed))
                observed["skill_error"] = "missing or mismatched company skill";
            if (!EquipInvader(game, unit, zone.absoluteDepth, observed) ||
                observed.contains("skill_error")) complete = false;
            if (skills && skills->aura) {
                observed["aura"] = skills->aura;
                observed["aura_rank"] = D2COMMON_GetUnitStat(unit, 151, skills->aura);
            }
            if (zone.testOnly) {
                observed["level"] = D2COMMON_GetUnitStat(unit, STAT_LEVEL, 0);
                observed["max_hp_raw"] = D2COMMON_GetUnitStat(unit, STAT_MAXHP, 0);
            }
        }
        if (!complete) report["error"] = result.value("error", std::string("invader identity or census incomplete"));
        return complete;
    };
    if (plan.hunters && !spawn(plan.nemesis, 1)) return;
    if (plan.hunters == 2 && !spawn(plan.secondNemesis, 1)) return;
    const int extra = plan.ReinforcementCount();
    if (plan.company && !spawn(plan.company->monster, plan.mercenaries - extra)) return;
    if (extra && !spawn(plan.reinforcement->monster, extra)) return;
    report["status"] = "spawned";
}
json CompleteArenaEncounter(void* game, UnitAny* player, int level) {
    if (!zoneSlots[level].configured || !PortalArea(player, level))
        return {{"ok", true}, {"status", "awaiting_native_arrival"}};
    AbyssTelemetry::Arrive(level);
    if (runEncounters[level] == kEncounterBuilding)
        return {{"ok", true}, {"status", "encounter_in_progress"}};
    std::string playerError;
    if (!ApplyZonePlayer(game, player, level, playerError)) {
        runError = playerError;
        return Failure(playerError);
    }
    if (!runPopulationReady[level] || runEncounters[level])
        return {{"ok", true}, {"status", "awaiting_native_population"}};
    ZoneSlot& zone = zoneSlots[level];
    if (SummitHunt(zone.kind)) {
        runEncounters[level] = kEncounterBuilding; // Native construction can reenter population completion.
    }
    if (zone.kind == Pending::ZoneKind::Merchant ||
        zone.kind == Pending::ZoneKind::Shrine ||
        zone.kind == Pending::ZoneKind::Chest ||
        SummitEvent(zone.kind))
        return CompleteNonCombatZone(game, player, level, zone);
    if (BossZone(zone.kind)) {
        runEncounters[level] = kEncounterBuilding;
        if (UberArena(level)) {
            StartUberArena(game, player, level, zone);
            runEncounters[level] = 2;
            return {{"ok", true}, {"status", "stock_uber_arena"}};
        }
        json boss = SpawnBossEncounter(game, player, level, zone);
        if (!runPopulationReady[level]) return boss;
        if (!boss.value("ok", false)) {
            if (zone.bossFormation.Extras())
                runError = boss.value("error", std::string("boss formation spawn uncertain"));
            return DegradeEncounter(level, std::move(boss));
        }
        runEncounters[level] = 2;
        return boss;
    }
    if (zone.kind == Pending::ZoneKind::Monster)
        runEncounters[level] = kEncounterBuilding; // Census deferral resets before construction.
    json result = EnsureArenaEncounter(game, player, level,
        zone.selectedMonsterClasses, zone.selectedMonsterClassCount,
        zone.configuredRow.wMonLvl[0],
        RoguelikeProgression::MinimumPackAtDepth(zone.absoluteDepth),
        zone.kind == Pending::ZoneKind::Monster ? &zone : nullptr);
    if (!result.value("ok", false)) return DegradeEncounter(level, std::move(result));
    if (!runPopulationReady[level]) return result;
    const unsigned extra = ExtraBossCount(zone.affixes);
    if (extra) {
        if (extra != 1)
            return DegradeEncounter(level, Failure("stock Duplicated boss magnitude changed"));
        const int extraClass = SupplementalMonsterClass(zone.selectedClassId);
        if (extraClass < 0)
            return DegradeEncounter(level, Failure("stock Duplicated affix has no valid supplemental monster class"));
        // S13's enabled 498/category-2005 map affix has no world switch
        // consumer. Reuse the verified native unique rank/spawn path once
        // after natural population, so this boss joins the same clear census.
        ServerMonsters::Request boss;
        boss.operation = ServerMonsters::Operation::Spawn;
        boss.encounterLevel = zone.configuredRow.wMonLvl[0];
        boss.enemies.push_back(ServerMonsters::Enemy{
            extraClass, -1, ServerMonsters::Rank::Unique, 1});
        json spawned = ServerMonsters::Execute(game, player, boss);
        if (!spawned.value("ok", false) || spawned.value("spawned_count", 0) != 1 ||
            !spawned.value("group_observation_complete", false) ||
            !spawned.contains("enemies") || spawned["enemies"].size() != 1 ||
            !spawned["enemies"][0].contains("id") ||
            !spawned["enemies"][0]["id"].is_number_unsigned() || !runError.empty()) {
            return DegradeEncounter(level,
                {{"ok", false}, {"status", "extra_boss_failed"}, {"detail", std::move(spawned)}});
        }
        runBossUnit[level] = spawned["enemies"][0]["id"].get<DWORD>();
        result["extra_boss"] = spawned["enemies"][0];
    }
    SpawnInvaders(game, player, level, zone);
    // Recount when construction may have changed the original census.
    const unsigned knownPopulation = result.value("living_hostiles", 0u);
    if (!InitializeZoneLoot(game, player, level, zone, knownPopulation, extra))
        return DegradeEncounter(level, Failure("final monster population unavailable for loot"));
    runEncounters[level] = result.value("status", "") == "natural_population" ? 1 : 2;
    // Only arm after certifying a populated pack. A disappearing monster can
    // lose its room before the post-kill listener can identify its arena.
    runClearRetry.store(true, std::memory_order_release);
    return result;
}
json ArmRun(void* game, UnitAny* player, const Pending& request);
void CancelTownArm() {
    depthSnapshot.store({}, std::memory_order_release);
    CombatTelemetry::StopRoguelikeKills();
    if (!ClearRunAuraSkill(runGame.load(std::memory_order_acquire), runPlayer)) {
        OutputDebugStringA("Roguelike town arm cleanup could not detach temporary aura skill\n");
        return;
    }
    essenceQuoteId.store(0, std::memory_order_release);
    UberMarket::Clear();
    gheedQuotes.Clear();
    ClearStarterQuotes();
    marketSaleLimit.store(0, std::memory_order_release);
    runGame.store(nullptr, std::memory_order_release);
    runStarterSettled.store(false, std::memory_order_release);
    runBossKillWitness.store(false, std::memory_order_release);
    runClearRetry.store(false, std::memory_order_release);
    runPlayer = nullptr;
    runEpoch.clear();
    runStage.store(0, std::memory_order_release);
    runRootLevel = 0;
    runArrivalLevel = 0;
    abyssEntryVoice.store(0, std::memory_order_release);
    pendingPortalSound.store(0);
    lastPortalSound.store(0);
    armedReroll = {};
    runItemUsePackets = 0;
    runItemUseStatus = 0;
}
// S13 sends inventory item-use packet 0x20 and belt item-use packet 0x26.
// The stock inventory callback at CF730 reaches D9BF0; pSpell9 AE4D0
// rejects blank state, so the owned custom items never reach that spell.
bool OwnedRunItemLocation(UnitAny* player, UnitAny* item, bool allowBelt) {
    if (!player || !item || !player->pInventory ||
        item->pItemData->pOwnerInventory != player->pInventory) return false;
    if (item->dwMode == ITEM_MODE_INV_STASH_CUBE_STORE &&
        item->pItemData->NodePage == NODEPAGE_STORAGE &&
        item->pItemData->ItemLocation == STORAGE_INVENTORY) return true;
    return allowBelt && item->dwMode == ITEM_MODE_IN_BELT &&
        item->pItemData->NodePage == NODEPAGE_BELTSLOTS;
}
UnitAny* OwnedUseItem(void* game, UnitAny* player, DWORD id, const char code[4],
    bool allowBelt = false) {
    if (!game || !player || player->dwType != UNIT_PLAYER ||
        !Readable(player->pInventory, sizeof(Inventory)) ||
        player->pInventory->pOwner != player ||
        !Readable(player->pPath, sizeof(Path)) ||
        !ObservationTelemetry::MatchesContext(runEpoch, game, player) ||
        runGame.load(std::memory_order_acquire) != game ||
        runPlayer != player) return nullptr;
    UnitAny* item = FindRolledItem(game, id);
    if (!item || !Readable(item->pItemData, sizeof(ItemData)) ||
        !OwnedRunItemLocation(player, item, allowBelt) ||
        player->pInventory->pCursorItem ||
        player->pPath->pTargetUnit == item) return nullptr;
    const ItemsTxt* text = D2COMMON_GetItemText(item->dwTxtFileNo);
    if (!Readable(text, sizeof(ItemsTxt)) || !text->buseable ||
        (text->wstate != 0 && text->wstate != 0xffff)) return nullptr;
    const auto* ticket = RoguelikeUber::TicketForCode(text->szCode);
    if (ticket) {
        if (text->dwpSpell != 12 || RoguelikeUber::TicketForCode(code) != ticket ||
            bool(text->bstackable) != (!memcmp(code, "usk", 3) || !memcmp(code, "pk", 2))) return nullptr;
    } else if (memcmp(text->szCode, code, 3) ||
        (text->szCode[3] != ' ' && text->szCode[3] != '\0') || text->dwpSpell != 9)
        return nullptr;
    if (text->bstackable) {
        if (!ticket && RoguelikeLoot::RerollEffectForCode(text->szCode) == RoguelikeLoot::RerollEffect::None)
            return nullptr;
        const DWORD count = D2COMMON_GetUnitStat(item, STAT_AMMOQUANTITY, 0);
        if (!count || count > text->dwmaxstack) return nullptr;
    }
    return item;
}
// D2Game+D9D41 sends the new quantity to the owner with packet 3E.
// Keep the same inventory unit for an unfinished stack, including its ID.
bool SpendPortalCharge(const BYTE* server, UnitAny* player, UnitAny* item, DWORD remaining) {
    const BYTE* send = server + 0x8B010;
    static const BYTE signature[] = {0x83,0xec,0x38,0x56,0x8b,0xf0,0x33,0xc0};
    if (!setNativeItemStat || !Readable(send, sizeof(signature)) ||
        memcmp(send, signature, sizeof(signature))) return false;
    setNativeItemStat(item, STAT_AMMOQUANTITY, static_cast<int>(remaining), 0);
    if (D2COMMON_GetUnitStat(item, STAT_AMMOQUANTITY, 0) != remaining) return false;
    void* client = player->pPlayerData->pClient;
    __asm {
        push remaining
        push STAT_AMMOQUANTITY
        push 1
        push client
        xor ebx, ebx
        mov eax, item
        call send
    }
    return true;
}
// Before stackable Edicts, the compact item stream omitted quantity. Upgrade
// only those legacy records, before automatic pickup can merge into a zero.
void UpgradePortalStacks(UnitAny* player) {
    constexpr DWORD compactSave = 0x00200000;
    Inventory* inventory = player->pInventory;
    if (!Readable(inventory, sizeof(Inventory)) || inventory->pOwner != player ||
        !Readable(player->pPlayerData, 0xA0) || !player->pPlayerData->pClient) return;
    const BYTE* server = reinterpret_cast<const BYTE*>(GetModuleHandleA("D2Game.dll"));
    if (!server) return;
    unsigned visited = 0;
    for (UnitAny* item = D2COMMON_GetItemFromInventory(inventory); item;
         item = D2COMMON_GetNextItemFromInventory(item)) {
        if (++visited > 4096 || !Readable(item, sizeof(UnitAny)) || item->dwType != UNIT_ITEM ||
            !Readable(item->pItemData, sizeof(ItemData)) ||
            item->pItemData->pOwnerInventory != inventory) break;
        if (!(item->pItemData->dwFlags & compactSave)) continue;
        const ItemsTxt* base = D2COMMON_GetItemText(item->dwTxtFileNo);
        if (!Readable(base, sizeof(ItemsTxt)) || !base->bstackable ||
            RoguelikeLoot::RerollEffectForCode(base->szCode) == RoguelikeLoot::RerollEffect::None)
            continue;
        if (D2COMMON_GetUnitStat(item, STAT_AMMOQUANTITY, 0) ||
            SpendPortalCharge(server, player, item, 1))
            item->pItemData->dwFlags &= ~compactSave;
    }
}
// S13 D39B0 is the stock post-use item action: ESI=item, EAX=item,
// ECX=player, stack=game, RET 4. It sends the inventory item update through
// 8C810, then D2D90 removes it from the inventory (D2Common remove at A748)
// and calls E20A0 to destroy the game unit. This is the same branch used by
// D9BF0 after a successful nonstackable pSpell. Preflight before mutation.
bool ConsumeRunItem(void* game, UnitAny* player, UnitAny* item,
    const char code[4], bool allowBelt = false) {
    if (!item || OwnedUseItem(game, player, item->dwUnitId, code, allowBelt) != item ||
        !Readable(player->pPlayerData, 0xA0) ||
        !Readable(player->pPlayerData->pClient, 0x1C4) ||
        *reinterpret_cast<void**>(
            reinterpret_cast<BYTE*>(player->pPlayerData->pClient) + 0x1A8) != game)
        return false;
    const BYTE* server = reinterpret_cast<const BYTE*>(GetModuleHandleA("D2GAME.dll"));
    if (!server) return false;
    if (RoguelikeLoot::RerollEffectForCode(code) != RoguelikeLoot::RerollEffect::None ||
        RoguelikeUber::TicketForCode(code)) {
        const DWORD count = D2COMMON_GetUnitStat(item, STAT_AMMOQUANTITY, 0);
        if (count > 1) return SpendPortalCharge(server, player, item, count - 1);
    }
    const BYTE* consume = server + 0xD39B0;
    __asm {
        push game
        mov ecx, player
        mov eax, item
        mov esi, item
        call consume
    }
    return true;
}
bool SupportedAuraServerFunction(WORD function) {
    return RoguelikeAura::SupportedServerFunction(function);
}
const SkillsTxt* RunAuraSkill(const RoguelikeAura::Config* config) {
    sgptDataTable* tables = Tables();
    if (!config || RoguelikeAura::FindBySkillId(config->skillId) != config ||
        !tables || !tables->pSkillsTxt ||
        config->skillId < 0 || static_cast<DWORD>(config->skillId) >= tables->dwSkillsRecs ||
        config->skillLevel < 1 || config->skillLevel > 99 ||
        config->durationSeconds < 1 || config->durationSeconds > 3600 ||
        !SupportedAuraServerFunction(static_cast<WORD>(config->serverFunction)))
        return nullptr;
    const SkillsTxt* skill = tables->pSkillsTxt + config->skillId;
    if (!Readable(skill, sizeof(SkillsTxt)) || skill->wSkillId != config->skillId ||
        !skill->dwFlags.bAura || skill->wSrvDoFunc != config->serverFunction ||
        !skill->wAuraState || skill->wAuraState >= tables->dwStatesTxtRecs)
        return nullptr;
    return skill;
}
using AuraGetUsedSkill = Skill* (__stdcall*)(UnitAny*);
using AuraSetUsedSkill = void (__stdcall*)(UnitAny*, Skill*);
struct RunAuraFunctions {
    AuraGetUsedSkill getUsedSkill = nullptr;
    AuraSetUsedSkill setUsedSkill = nullptr;
};
bool RunAuraSkillAccessorsMatch(AuraGetUsedSkill getUsedSkill,
    AuraSetUsedSkill setUsedSkill) {
    if (!getUsedSkill || !setUsedSkill) return false;
    const BYTE* getter = reinterpret_cast<const BYTE*>(getUsedSkill);
    const BYTE* setter = reinterpret_cast<const BYTE*>(setUsedSkill);
    static const BYTE prefix[] = {0x8b,0x44,0x24,0x04,0x85,0xc0,0x75,0x1f};
    static const BYTE getterTail[] = {0x8b,0x40,0x10,0xc2,0x04,0x00};
    static const BYTE setterTail[] = {
        0x8b,0x4c,0x24,0x08,0x89,0x48,0x10,0xc2,0x08,0x00};
    return Readable(getter, 0x3A) && Readable(setter, 0x3B) &&
        !memcmp(getter, prefix, sizeof(prefix)) &&
        !memcmp(setter, prefix, sizeof(prefix)) &&
        !memcmp(getter + 0x34, getterTail, sizeof(getterTail)) &&
        !memcmp(setter + 0x31, setterTail, sizeof(setterTail));
}
// S13 D2Common ordinals 10511/11103 read/write pInfo+0x10.
bool BindRunAuraSkillContext(RunAuraFunctions& functions) {
    HMODULE common = GetModuleHandleA("D2Common.dll");
    if (!common) {
        runAura.error = "D2Common aura skill context unavailable";
        return false;
    }
    const auto getUsedSkill = reinterpret_cast<AuraGetUsedSkill>(
        GetProcAddress(common, MAKEINTRESOURCEA(10511)));
    const auto setUsedSkill = reinterpret_cast<AuraSetUsedSkill>(
        GetProcAddress(common, MAKEINTRESOURCEA(11103)));
    if (!RunAuraSkillAccessorsMatch(getUsedSkill, setUsedSkill)) {
        runAura.error = "S13 D2Common used-skill accessor signature mismatch";
        return false;
    }
    functions.getUsedSkill = getUsedSkill;
    functions.setUsedSkill = setUsedSkill;
    return true;
}
bool NearbyAuraStatePresent(UnitAny* player, WORD auraState) {
    if (!Readable(player, sizeof(UnitAny)) ||
        !Readable(player->pPath, sizeof(Path)) ||
        !Readable(player->pPath->pRoom1, sizeof(Room1)) ||
        !Readable(player->pPath->pRoom1->pRoom2, sizeof(Room2)) ||
        !Readable(player->pPath->pRoom1->pRoom2->pLevel, sizeof(Level)))
        return false;
    Level* area = player->pPath->pRoom1->pRoom2->pLevel;
    unsigned rooms = 0, units = 0;
    for (Room2* metadata = area->pRoom2First; metadata;
         metadata = metadata->pRoom2Next) {
        if (++rooms > 512 || !Readable(metadata, sizeof(Room2)) ||
            metadata->pLevel != area)
            return false;
        Room1* room = metadata->pRoom1;
        if (!room) continue;
        if (!Readable(room, sizeof(Room1))) return false;
        for (UnitAny* unit = room->pUnitFirst; unit; unit = unit->pRoomNext) {
            if (++units > 8192 || !Readable(unit, sizeof(UnitAny))) return false;
            if (unit->dwType != UNIT_MONSTER ||
                unit->dwMode == NPC_MODE_DEATH || unit->dwMode == NPC_MODE_DEAD ||
                !Readable(unit->pPath, sizeof(Path)) ||
                !Readable(unit->pPath->pRoom1, sizeof(Room1)) ||
                !Readable(unit->pPath->pRoom1->pRoom2, sizeof(Room2)) ||
                unit->pPath->pRoom1->pRoom2->pLevel != area ||
                D2COMMON_GetUnitStat(unit, STAT_ALIGNMENT, 0) != 0)
                continue;
            if (D2COMMON_GetStateStatList(unit, auraState)) return true;
        }
    }
    return false;
}
bool RunAuraStateEstablished(UnitAny* player, const SkillsTxt* skill,
    const RoguelikeAura::Config* config) {
    StatList* state = D2COMMON_GetStateStatList(player, skill->wAuraState);
    bool prayerStatVerified = false;
    if (config->skillId == 99 && state && skill->wPassiveStat1 == 74) {
        D2COMMON_SetPropertyStat(state, 74, config->skillLevel, 0);
        prayerStatVerified =
            D2COMMON_GetStatValueFromStatList(state, 74, 0) ==
                config->skillLevel &&
            D2COMMON_GetUnitStat(player, 74, 0) >=
                static_cast<DWORD>(config->skillLevel);
    }
    const bool statePresent = state != nullptr ||
        NearbyAuraStatePresent(player, skill->wAuraState);
    return RoguelikeAura::ActivationEstablished(
        config->serverFunction, config->skillId, statePresent,
        prayerStatVerified);
}
bool FindRunAuraTarget(UnitAny* player, DWORD& targetId, DWORD& targetType) {
    if (!Readable(player, sizeof(UnitAny)) ||
        !Readable(player->pPath, sizeof(Path)) ||
        !Readable(player->pPath->pRoom1, sizeof(Room1)) ||
        !Readable(player->pPath->pRoom1->pRoom2, sizeof(Room2)) ||
        !Readable(player->pPath->pRoom1->pRoom2->pLevel, sizeof(Level)))
        return false;
    Level* area = player->pPath->pRoom1->pRoom2->pLevel;
    int bestDistance = 51;
    DWORD bestId = 0;
    unsigned rooms = 0, units = 0;
    for (Room2* metadata = area->pRoom2First; metadata;
         metadata = metadata->pRoom2Next) {
        if (++rooms > 512 || !Readable(metadata, sizeof(Room2)) ||
            metadata->pLevel != area)
            return false;
        Room1* room = metadata->pRoom1;
        if (!room) continue;
        if (!Readable(room, sizeof(Room1))) return false;
        for (UnitAny* unit = room->pUnitFirst; unit; unit = unit->pRoomNext) {
            if (++units > 8192 || !Readable(unit, sizeof(UnitAny))) return false;
            if (unit->dwType != UNIT_MONSTER ||
                unit->dwMode == NPC_MODE_DEATH || unit->dwMode == NPC_MODE_DEAD ||
                D2COMMON_GetUnitStat(unit, STAT_ALIGNMENT, 0) != 0 ||
                !Readable(unit->pPath, sizeof(Path)) ||
                !Readable(unit->pPath->pRoom1, sizeof(Room1)) ||
                !Readable(unit->pPath->pRoom1->pRoom2, sizeof(Room2)) ||
                unit->pPath->pRoom1->pRoom2->pLevel != area)
                continue;
            const int distance = D2COMMON_GetUnitDistance(player, unit);
            if (distance < 0 || distance >= bestDistance) continue;
            bestDistance = distance;
            bestId = unit->dwUnitId;
        }
    }
    targetId = bestId ? bestId : player->dwUnitId;
    targetType = bestId ? UNIT_MONSTER : UNIT_PLAYER;
    return true;
}
void StopRunAuraPulse() {
    runAuraPending.store(false, std::memory_order_release);
    runAuraCastState.store(RunAuraCastState::Idle, std::memory_order_release);
    runAuraCastSkill.store(0, std::memory_order_release);
    runAuraCastTarget.store(0, std::memory_order_release);
    runAuraCastTargetType.store(UNIT_PLAYER, std::memory_order_release);
}
void ResetRunAuraLifecycle() {
    StopRunAuraPulse();
    runAura = {};
}
bool ClearRunAuraSkill(void* game, UnitAny* player) {
    if (!runAuraTemporarySkill.pSkillInfo) {
        ResetRunAuraLifecycle();
        return true;
    }
    if (game != runAura.game || !player ||
        !Readable(player, sizeof(UnitAny)) ||
        player->dwUnitId != runAura.playerId ||
        !Readable(player->pInfo, 0x14)) {
        StopRunAuraPulse();
        runAura.error = "temporary aura skill owner unavailable for cleanup";
        return false;
    }
    Skill** link = &player->pInfo->pFirstSkill;
    bool chainValid = true;
    for (unsigned visited = 0; *link; ++visited) {
        if (visited >= 4096 || !Readable(*link, sizeof(Skill))) {
            chainValid = false;
            break;
        }
        if (*link == &runAuraTemporarySkill) {
            *link = runAuraTemporarySkill.pNextSkill;
            break;
        }
        link = &(*link)->pNextSkill;
    }
    if (!chainValid) {
        StopRunAuraPulse();
        runAura.error = "temporary aura skill chain became unreadable";
        return false;
    }
    if (player->pInfo->pRightSkill == &runAuraTemporarySkill)
        player->pInfo->pRightSkill = runAura.previousRight;
    RunAuraFunctions functions{};
    if (!BindRunAuraSkillContext(functions)) {
        StopRunAuraPulse();
        return false;
    }
    if (functions.getUsedSkill(player) == &runAuraTemporarySkill)
        functions.setUsedSkill(player, runAura.previousUsed);
    if (player->pInfo->pRightSkill == &runAuraTemporarySkill ||
        functions.getUsedSkill(player) == &runAuraTemporarySkill) {
        StopRunAuraPulse();
        runAura.error = "temporary aura skill remained selected after cleanup";
        return false;
    }
    runAuraTemporarySkill = {};
    ResetRunAuraLifecycle();
    return true;
}
void FailRunAura(void* game, UnitAny* player, const std::string& error) {
    if (!ClearRunAuraSkill(game, player)) {
        runAura.error = error + "; temporary aura skill cleanup incomplete";
        return;
    }
    runAura.error = error;
}
void PulseRunAura(void* game, UnitAny* player) {
    const RunAuraCastState castState =
        runAuraCastState.load(std::memory_order_acquire);
    if (castState == RunAuraCastState::Idle &&
        !runAuraPending.load(std::memory_order_acquire))
        return;
    if (!game || !player || runAura.game != game ||
        runAura.playerId != player->dwUnitId || runAura.epoch != runEpoch ||
        !runAura.config || runGame.load(std::memory_order_acquire) != game ||
        runPlayer != player ||
        !ObservationTelemetry::MatchesContext(runEpoch, game, player)) {
        if (game == runAura.game && player &&
            player->dwUnitId == runAura.playerId)
            FailRunAura(game, player, "aura run context changed");
        else {
            runAuraPending.store(false, std::memory_order_release);
            runAuraCastState.store(RunAuraCastState::Idle,
                std::memory_order_release);
        }
        return;
    }
    const DWORD frame = *reinterpret_cast<const DWORD*>(
        reinterpret_cast<const BYTE*>(game) + 0xA8);
    if (castState != RunAuraCastState::Idle) {
        if (!PortalArea(player, runStage.load(std::memory_order_acquire))) {
            FailRunAura(game, player, "aura activation left the active run area");
            return;
        }
        if (castState == RunAuraCastState::Failed) {
            FailRunAura(game, player, "native aura selection or target-use packet failed");
            return;
        }
        if (castState != RunAuraCastState::Sent) return;
        const RoguelikeAura::Config* config = runAura.config;
        const SkillsTxt* skill = RunAuraSkill(config);
        if (!skill) {
            FailRunAura(game, player, "configured native Paladin aura unavailable");
            return;
        }
        if (RunAuraStateEstablished(player, skill, config)) {
            UnitAny* item = FindRolledItem(game, runAura.itemId);
            if (!item || !ConsumeRunItem(
                    game, player, item, config->itemCode, true)) {
                FailRunAura(game, player, "native aura activated but item debit failed");
                return;
            }
            runAura.endFrame =
                frame + static_cast<DWORD>(config->durationSeconds * 25);
            runAuraPending.store(true, std::memory_order_release);
            runAuraCastState.store(RunAuraCastState::Idle,
                std::memory_order_release);
            return;
        }
        if (static_cast<LONG>(frame - runAura.activationDeadlineFrame) >= 0)
            FailRunAura(game, player,
                "native skill cast did not establish the requested aura state");
        return;
    }
    if (static_cast<LONG>(frame - runAura.endFrame) >= 0)
        ClearRunAuraSkill(game, player);
}
int UseAuraItem(void* game, UnitAny* player, UnitAny* item,
    const RoguelikeAura::Config* config) {
    const SkillsTxt* skill = RunAuraSkill(config);
    if (!skill) {
        runAura.error = "configured native Paladin aura unavailable";
        return 3;
    }
    if (runAuraPending.load(std::memory_order_acquire) ||
        runAuraCastState.load(std::memory_order_acquire) !=
            RunAuraCastState::Idle)
        return 3;
    if (runAuraTemporarySkill.pSkillInfo) {
        runAura.error = "previous temporary aura skill cleanup incomplete";
        return 3;
    }
    if (!Readable(player, sizeof(UnitAny)) || !Readable(player->pInfo, 0x14) ||
        !Readable(item, sizeof(UnitAny)) ||
        !Readable(reinterpret_cast<const BYTE*>(game) + 0xA8, sizeof(DWORD))) {
        runAura.error = "S13 aura player, item, or frame unavailable";
        return 3;
    }
    RunAuraFunctions functions{};
    if (!BindRunAuraSkillContext(functions)) return 3;
    DWORD targetId = 0, targetType = UNIT_PLAYER;
    if (!FindRunAuraTarget(player, targetId, targetType)) {
        runAura.error = "no valid native aura target context";
        return 3;
    }
    const DWORD frame = *reinterpret_cast<const DWORD*>(
        reinterpret_cast<const BYTE*>(game) + 0xA8);
    runAura = {};
    runAura.game = game;
    runAura.playerId = player->dwUnitId;
    runAura.config = config;
    runAura.epoch = runEpoch;
    runAura.activationDeadlineFrame = frame + 125;
    runAura.itemId = item->dwUnitId;
    runAura.previousFirst = player->pInfo->pFirstSkill;
    runAura.previousRight = player->pInfo->pRightSkill;
    runAura.previousUsed = functions.getUsedSkill(player);
    runAura.error.clear();
    runAuraTemporarySkill = {};
    runAuraTemporarySkill.pSkillInfo = const_cast<SkillsTxt*>(skill);
    runAuraTemporarySkill.mode = 3;
    runAuraTemporarySkill.flags = 0;
    runAuraTemporarySkill.skillLevel =
        static_cast<DWORD>(config->skillLevel);
    runAuraTemporarySkill.itemGUID = -1;
    runAuraTemporarySkill.pNextSkill = runAura.previousFirst;
    player->pInfo->pFirstSkill = &runAuraTemporarySkill;
    if (player->pInfo->pFirstSkill != &runAuraTemporarySkill) {
        runAura = {};
        runAura.error = "S13 temporary aura skill chain install failed";
        return 3;
    }
    runAuraCastSkill.store(static_cast<WORD>(skill->wSkillId),
        std::memory_order_relaxed);
    runAuraCastTarget.store(targetId, std::memory_order_relaxed);
    runAuraCastTargetType.store(targetType, std::memory_order_relaxed);
    runAuraCastState.store(RunAuraCastState::Send, std::memory_order_release);
    return 0;
}
// Packet 0x20 uses the inventory callback; packet 0x26 uses the belt callback.
bool RunItemPacketLocation(const BYTE* packet, UnitAny* player, UnitAny* item,
    bool beltPacket) {
    if (!packet || !player || !item ||
        !Readable(player->pPath, sizeof(Path)) ||
        !Readable(item->pItemData, sizeof(ItemData))) return false;
    const bool itemInBelt = item->dwMode == ITEM_MODE_IN_BELT &&
        item->pItemData->NodePage == NODEPAGE_BELTSLOTS;
    if (itemInBelt != beltPacket) return false;
    DWORD x = 0, y = 0;
    memcpy(&x, packet + 5, sizeof(x));
    memcpy(&y, packet + 9, sizeof(y));
    if (beltPacket) return x == 0 && y == 0;
    return x == player->pPath->xPos && y == player->pPath->yPos;
}
int RunItemUseHook(void* game, UnitAny* player, BYTE* packet, int size,
    bool beltPacket) {
    Chat original = beltPacket ? originalUseBeltItem : originalUseItem;
    if (!original) return 3;
    if (!hookPairReady.load(std::memory_order_acquire) || !packet || size != 13 ||
        packet[0] != (beltPacket ? 0x26 : 0x20))
        return original(game, player, packet, size);
    ++runItemUsePackets;
    runItemUseStatus = 1;
    DWORD itemId;
    memcpy(&itemId, packet + 1, sizeof(itemId));
    UnitAny* item = FindRolledItem(game, itemId);
    if (!item || !Readable(item->pItemData, sizeof(ItemData))) {
        runItemUseStatus = 2;
        return original(game, player, packet, size);
    }
    const ItemsTxt* text = D2COMMON_GetItemText(item->dwTxtFileNo);
    if (!Readable(text, sizeof(ItemsTxt))) {
        runItemUseStatus = 3;
        return 3;
    }
    const RoguelikeLoot::RerollEffect rerollEffect =
        RoguelikeLoot::RerollEffectForCode(text->szCode);
    const bool reroll = rerollEffect != RoguelikeLoot::RerollEffect::None;
    const RoguelikeAura::Config* aura = RoguelikeAura::FindByCode(text->szCode);
    const auto* ticket = RoguelikeUber::TicketForCode(text->szCode);
    if (!reroll && !aura && !ticket) return original(game, player, packet, size);
    if (reroll || ticket) armedReroll = {};
    if (!OwnedUseItem(game, player, itemId,
            aura ? aura->itemCode : text->szCode, aura != nullptr)) {
        runItemUseStatus = 5; return 3;
    }
    if (!PortalArea(player, runStage.load(std::memory_order_acquire))) {
        runItemUseStatus = 6; return 3;
    }
    if (!runError.empty()) { runItemUseStatus = 7; return 3; }
    if (!RunItemPacketLocation(packet, player, item, beltPacket)) {
        runItemUseStatus = 8; return 3;
    }
    if (aura) {
        const int result = UseAuraItem(game, player, item, aura);
        runItemUseStatus = result == 0 ? 11 : 12;
        return result;
    }
    const int source = runStage.load(std::memory_order_acquire);
    if (source < 13 || source > 254 || !runCleared[source]) {
        runItemUseStatus = 9; return 3;
    }
    RoguelikeUber::Reservation reservation{};
    if (ticket) {
        const int tier = UberTicketTier(item);
        if (!runActiveSerial || !RoguelikeUber::ValidTier(ticket->classId, tier)) {
            runItemUseStatus = 4; return 3;
        }
        reservation = {ticket, tier, runActiveSerial};
    }
    armedReroll = {game, player->dwUnitId, itemId, source, runEpoch, rerollEffect, reservation};
    runItemUseStatus = 10;
    return 0;
}
int __fastcall UseInventoryItemHook(void* game, UnitAny* player, BYTE* packet, int size) {
    return RunItemUseHook(game, player, packet, size, false);
}
int __fastcall UseBeltItemHook(void* game, UnitAny* player, BYTE* packet, int size) {
    return RunItemUseHook(game, player, packet, size, true);
}
json BeginRunResume(void* game, UnitAny* player, const Pending& entry,
    DWORD townEntryId, UnitAny* townEntry);
void ContinueRunResume(void* game, UnitAny* player);
int CompleteForgeChoice(void* game, UnitAny* player, int level,
    DWORD objectId, std::string& rejectionReason) {
    rejectionReason.clear();
    auto reject = [&](const std::string& reason) {
        rejectionReason = reason;
        if (rejectionReason.size() > 128) rejectionReason.resize(128);
        return 3;
    };
    if (!game || !player || !PortalArea(player, level) ||
        runStage.load(std::memory_order_acquire) != level ||
        !zoneSlots[level].configured ||
        zoneSlots[level].kind != Pending::ZoneKind::Forge ||
        !runCleared[level] || !runError.empty() ||
        zoneSlots[level].forgeSelection >= 0 ||
        zoneSlots[level].forgeTokenDropped ||
        !zoneSlots[level].forgeCount || zoneSlots[level].forgeCount > 3)
        return reject("Forge offer is inactive or already committed");
    ZoneSlot& forge = zoneSlots[level];
    unsigned selected = forge.forgeCount;
    for (unsigned index = 0; index < forge.forgeCount; ++index)
        if (forge.forgeObjectIds[index] == objectId) {
            selected = index;
            break;
        }
    if (selected == forge.forgeCount ||
        forge.forgeEffects[selected] >= RoguelikeProgression::forgeEffectCount)
        return reject("Forge object ID or effect is not offered");
    UnitAny* object = FindServerObject(game, objectId, 193);
    if (!object || object->dwType != UNIT_OBJECT ||
        object->dwTxtFileNo != 193 || object->dwMode != 0 ||
        !Readable(object->pObjectData, sizeof(ObjectData)) ||
        !Readable(object->pObjectData->pTxt, sizeof(ObjectTxt)) ||
        object->pObjectData->pTxt->nOperateFn != 28 ||
        !Readable(object->pObjectPath, sizeof(ObjectPath)) ||
        !Readable(object->pObjectPath->pRoom1, sizeof(Room1)) ||
        !Readable(object->pObjectPath->pRoom1->pRoom2, sizeof(Room2)) ||
        !Readable(object->pObjectPath->pRoom1->pRoom2->pLevel, sizeof(Level)) ||
        object->pObjectPath->pRoom1->pRoom2->pLevel->dwLevelNo !=
            static_cast<DWORD>(level) ||
        D2COMMON_GetUnitDistance(player, object) >= 9)
        return reject("Forge object identity, operation, area, or range mismatch");
    bool owned = false;
    for (size_t index = 0; index < runOwnedObjectCount; ++index) {
        const RunOwnedObject& record = runOwnedObjects[index];
        if (record.game == game && record.unitId == objectId &&
            record.playerId == player->dwUnitId &&
            RunOwnedObjectMatches(game, record, object)) {
            owned = true;
            break;
        }
    }
    const unsigned effect = forge.forgeEffects[selected];
    std::array<bool, RoguelikeProgression::forgeEffectCount> excluded{};
    std::string eligibilityError;
    if (!ForgeEligibleEffects(player, excluded, eligibilityError)) {
        return reject(eligibilityError.empty() ?
            std::string("eligible Tome unavailable") : eligibilityError);
    }
    if (excluded[effect])
        return reject("selected Forge effect is no longer eligible");
    if (!owned) return reject("Forge object ownership mismatch");
    if (!ReleaseSelectedTarget(player))
        return reject("player target release failed");
    forge.forgeSelection = static_cast<int>(effect);
    const int playerLevel = MarketCharacterLevel();
    if (playerLevel < 1 || playerLevel > 99) {
        forge.forgeSelection = -1;
        return reject("player character level is invalid");
    }
    const DWORD entropy = GetTickCount() ^ player->dwUnitId ^
        objectId ^ static_cast<DWORD>(runActiveSerial);
    json token = DropForgeToken(game, player, effect, playerLevel, entropy);
    if (!token.value("ok", false)) {
        if (token.value("cleanup_uncertain", false))
            runError = "Forge token cleanup is uncertain; the run has stopped";
        else forge.forgeSelection = -1;
        return reject(token.value("error",
            std::string("Forge token drop failed")));
    }
    forge.forgeTokenDropped = true;
    AbyssTelemetry::Outcome(AbyssTelemetry::Tome, effect + 1);
    forge.forgeTokenId = token["item_id"].get<DWORD>();
    RollUberSource(game, player, nullptr, forge, RoguelikeUberSources::Forge);
    for (unsigned index = 0; index < forge.forgeCount; ++index) {
        const DWORD id = forge.forgeObjectIds[index];
        UnitAny* alternative = FindServerObject(game, id, 193);
        if (alternative) {
            const char* reason = nullptr;
            if (!RemoveOwnedObject(game, player, id, alternative,
                    &reason, true)) {
                return reject("Forge alternatives could not be safely disabled");
            }
            ForgetRunOwnedObject(game, id, alternative);
        }
        std::lock_guard<std::mutex> lock(mutex);
        choiceNames.erase(id);
        forge.forgeObjectIds[index] = 0;
    }
    ServerSpawns::OfferChoices(game, level);
    return runError.empty() ? 0 : reject(runError);
}
void ResolveForgeInteractionReceipts(DWORD objectId, int result,
    const std::string& failureReason) {
    const int level = runStage.load(std::memory_order_acquire);
    if (level < 1 || level >= 255) return;
    const ZoneSlot& forge = zoneSlots[level];
    const bool committed = RoguelikeProgression::ForgeChoiceReopensPortals(
        forge.forgeSelection, forge.forgeTokenDropped);
    std::lock_guard<std::mutex> lock(mutex);
    for (auto& entry : portalReceipts) {
        json& receipt = entry.second.second;
        if (!receipt.is_object() || receipt.value("status", std::string()) !=
                "requested" ||
            receipt.value("expected_epoch", std::string()) != runEpoch ||
            !receipt.contains("object_id") || receipt["object_id"] != objectId)
            continue;
        receipt["ok"] = committed && result == 0;
        receipt["status"] = committed ?
            (result == 0 ? "selected" : "committed_with_error") : "rejected";
        receipt["selected_effect"] = forge.forgeSelection;
        receipt["token_dropped"] = forge.forgeTokenDropped;
        receipt["token_id"] = forge.forgeTokenId;
        if (!failureReason.empty())
            receipt["failure_reason"] = failureReason.substr(0, 128);
    }
}
// A test portal belongs to one healthy, active one-way run. Its source
// need not be cleared; that exception is not a kill or progression event.
bool ActiveTestPortalSource(void* game, UnitAny* player, const Pending& choice) {
    const int source = choice.triggerSource;
    return LabProfile::Port() > 0 && game && runGame.load(std::memory_order_acquire) == game &&
        player && player == runPlayer && player->dwUnitId == choice.playerId &&
        player->dwMode != PLAYER_MODE_DEATH && player->dwMode != PLAYER_MODE_DEAD &&
        source >= 13 && source <= 254 && runStage.load(std::memory_order_acquire) == source &&
        PortalArea(player, source) && choice.expectedEpoch == runEpoch &&
        ObservationTelemetry::MatchesContext(runEpoch, game, player) &&
        runActiveSerial && !runResume.active && !runArrivalLevel &&
        !runDeathHandled.load(std::memory_order_acquire) &&
        runRouteNext[source] < 0 && runError.empty();
}
// D2Game packet 0x13 callback: intercept only source objects generated by this run.
int __fastcall ClickHook(void* game, UnitAny* player, BYTE* packet, int size) {
    if (!packet || size != 9 || packet[0] != 0x13)
        return originalClick(game, player, packet, size);
    DWORD unitType;
    memcpy(&unitType, packet + 1, sizeof(unitType));
    DWORD objectId;
    memcpy(&objectId, packet + 5, sizeof(objectId));
    const int activeLevel = runStage.load(std::memory_order_acquire);
    if (unitType == UNIT_MONSTER) {
        const int result = originalClick(game, player, packet, size);
        if (result == 0 && player && player == runPlayer &&
            game == runGame.load(std::memory_order_acquire) && zoneGame == game &&
            activeLevel >= 13 && activeLevel < 255 && runCleared[activeLevel] &&
            zoneSlots[activeLevel].kind == Pending::ZoneKind::Merchant &&
            PortalArea(player, activeLevel)) {
            UnitAny* npc = FindServerMonster(game, objectId);
            Room1* npcRoom = npc ? D2COMMON_GetRoomFromUnit(npc) : nullptr;
            if (npc && RoguelikeMarketVendor(npc->dwTxtFileNo) &&
                Readable(npcRoom, sizeof(Room1)) &&
                Readable(npcRoom->pRoom2, sizeof(Room2)) &&
                npcRoom->pRoom2->pLevel == player->pPath->pRoom1->pRoom2->pLevel &&
                D2COMMON_GetUnitDistance(player, npc) < 9) {
                const DWORD life = D2COMMON_GetUnitStat(player, STAT_HP, 0);
                const DWORD maximum = D2COMMON_GetUnitStat(player, STAT_MAXHP, 0);
                if (life && life < maximum) {
                    std::string error;
                    CharacterState::RestoreLivingOrStarterLife(game, player, error);
                }
            }
        }
        return result;
    }
    if (unitType != UNIT_OBJECT) return originalClick(game, player, packet, size);
    if (activeLevel > 0 && activeLevel < 255 &&
        zoneSlots[activeLevel].kind == Pending::ZoneKind::Forge) {
        for (unsigned index = 0;
             index < zoneSlots[activeLevel].forgeCount && index < 3; ++index) {
            if (zoneSlots[activeLevel].forgeObjectIds[index] != objectId)
                continue;
            std::string failureReason;
            if (!hookPairReady.load(std::memory_order_acquire) || !player) {
                failureReason = "Forge click interceptor is unavailable";
                ResolveForgeInteractionReceipts(objectId, 3, failureReason);
                return 3;
            }
            const int result = CompleteForgeChoice(game, player, activeLevel,
                objectId, failureReason);
            ResolveForgeInteractionReceipts(objectId, result, failureReason);
            return result;
        }
    }
    if (!hookPairReady.load(std::memory_order_acquire))
        return originalClick(game, player, packet, size);
    std::shared_ptr<Pending> choice;
    {
        std::lock_guard<std::mutex> lock(mutex);
        for (const auto& [id, request] : ownedJobs) {
            if (!request->triggerJob || !request->completed ||
                !player || request->playerId != player->dwUnitId ||
                !PortalArea(player, request->triggerSource) ||
                !ObservationTelemetry::MatchesContext(request->expectedEpoch, game, player))
                continue;
            auto receipt = portalReceipts.find(id);
            if (receipt != portalReceipts.end() &&
                receipt->second.second.value("object_id", json()) == objectId) {
                if (receipt->second.second.value("status", "") != "created") return 3;
                choice = request;
                break;
            }
        }
    }
    if (!choice) return originalClick(game, player, packet, size);
    if (!ObservationTelemetry::MatchesContext(choice->expectedEpoch, game, player) ||
        !player || player->dwUnitId != choice->playerId ||
        !PortalArea(player, choice->triggerSource) ||
        !TargetAvailable(player, *choice->triggerJob))
        return 3;
    UnitAny* trigger = FindServerObject(game, objectId);
    if (!trigger || !trigger->pObjectPath ||
        !Readable(trigger->pObjectPath, sizeof(ObjectPath)) ||
        !trigger->pObjectPath->pRoom1 ||
        !Readable(trigger->pObjectPath->pRoom1, sizeof(Room1)) ||
        !trigger->pObjectPath->pRoom1->pRoom2 ||
        !Readable(trigger->pObjectPath->pRoom1->pRoom2, sizeof(Room2)) ||
        !trigger->pObjectPath->pRoom1->pRoom2->pLevel ||
        !Readable(trigger->pObjectPath->pRoom1->pRoom2->pLevel, sizeof(Level)) ||
        trigger->pObjectPath->pRoom1->pRoom2->pLevel->dwLevelNo != choice->triggerSource ||
        trigger->dwOwnerType == UNIT_OBJECT) return 3;
    // A town checkpoint can carry a lab roll, but it starts the run rather
    // than selecting a test portal inside an already armed run.
    const bool testChoice = !choice->townEntry && choice->zoneJob && choice->zoneJob->testOnly;
    if (testChoice && (choice->runSerial != runActiveSerial ||
        !ActiveTestPortalSource(game, player, *choice) ||
        D2COMMON_GetUnitDistance(player, trigger) >= 9))
        return 3;
    if (armedReroll.itemId) {
        const ArmedReroll armed = std::move(armedReroll);
        armedReroll = {};
        if (armed.game != game || armed.playerId != choice->playerId ||
            armed.epoch != choice->expectedEpoch ||
            armed.source != choice->triggerSource || choice->townEntry ||
            (!armed.uber.ticket && armed.effect == RoguelikeLoot::RerollEffect::None))
            return 3;
        return ServerSpawns::RerollOfferedChoice(game, player, choice, objectId, armed) ? 0 : 3;
    }
    const bool hadSelectedTarget = player->pPath->pTargetUnit == trigger;
    // No portal or destination has changed. A failed target release must
    // not consume this exit or lock the other two.
    if (!ReleaseSelectedTarget(player)) return 3;
    {
        std::lock_guard<std::mutex> lock(mutex);
        auto selected = selectedTriggerEpochBySource.find(choice->triggerSource);
        if (selected != selectedTriggerEpochBySource.end() &&
            selected->second == choice->expectedEpoch) return 3;
        selectedTriggerEpochBySource[choice->triggerSource] = choice->expectedEpoch;
    }
    json arm = choice->townEntry ? ArmRun(game, player, *choice) :
        json{{"ok", true}, {"status", "already_armed"}};
    if (choice->resumeRun) {
        json resumed = arm.value("ok", false) && choice->resumeSnapshot ?
            BeginRunResume(game, player, *choice, objectId, trigger) :
            Failure("saved route resume request is incomplete");
        const int resumedResult = resumed.value("ok", false) ? 0 : 3;
        std::lock_guard<std::mutex> lock(mutex);
        auto& receipt = portalReceipts.at(choice->id).second;
        receipt["selection"] = {{"arm", std::move(arm)},
            {"resume", std::move(resumed)},
            {"target_released", hadSelectedTarget}};
        receipt["status"] = resumedResult == 0 ?
            "resume_transition_requested" : "transition_uncertain";
        return resumedResult;
    }
    bool startedWrite = false;
    json roll = choice->townEntry ? json{{"ok", true}, {"status", "first_arena"}} :
        ConfigureZone(game, player, *choice, &startedWrite);
    if (!choice->townEntry && !roll.value("ok", false) && !startedWrite) {
        // Validation failed before changing the destination. Leave every
        // original choice selectable; never retry an uncertain native write.
        std::lock_guard<std::mutex> lock(mutex);
        selectedTriggerEpochBySource.erase(choice->triggerSource);
        portalReceipts.at(choice->id).second["selection"] = {{"roll", std::move(roll)}};
        return 3;
    }
    json transit = {{"ok", false}, {"error", "one-way route transition not attempted"}};
    int result = 3;
    json population = {{"ok", true}, {"status", "awaiting_native_population"}};
    if (arm.value("ok", false) && roll.value("ok", false)) {
        const int source = choice->triggerSource;
        const int destination = *choice->triggerJob;
        if (source < 1 || source >= 255 || destination < 1 ||
            destination >= 255 ||
            (runRouteNext[source] >= 0 && runRouteNext[source] != destination) ||
            (runRouteParent[destination] >= 0 &&
                runRouteParent[destination] != source)) {
            transit = Failure("selected route conflicts with the saved one-way path");
        } else {
            std::string error;
            if (!RetireZonePlayer(game, player, source, error)) {
                runError = error;
                transit = Failure(error);
            } else {
                bool sourceRetired = false;
                json choiceCleanup;
                if (choice->townEntry) {
                    const char* reason = nullptr;
                    sourceRetired = RetireSelectedTownEntry(game, player,
                        objectId, trigger, &reason);
                    if (!sourceRetired) {
                        transit = Failure("selected town entry could not be retired");
                        transit["cleanup_reason"] =
                            reason ? reason : "object_removal_failed";
                    }
                } else {
                    choiceCleanup = RetireSourceChoices(game, player,
                        source, objectId, trigger);
                    sourceRetired = choiceCleanup.value("ok", false);
                    if (!sourceRetired) {
                        runError = "source choice retirement uncertain";
                        transit = Failure(runError);
                        transit["cleanup"] = choiceCleanup;
                    }
                }
                if (sourceRetired) {
                    // A placement retry belongs to the arena just retired, not
                    // to the uncleared destination of an early lab departure.
                    runChoicePlacementPending.store(false, std::memory_order_release);
                    if (choice->townEntry)
                        runStage.store(source, std::memory_order_release);
                    runArrivalLevel = destination;
                    transit = WarpToFreshLevel(game, player, destination);
                    if (choice->townEntry)
                        transit["source_entry_removed"] = true;
                    if (!choice->townEntry)
                        transit["source_choice_cleanup"] = choiceCleanup;
                    if (transit.value("ok", false) || PortalArea(player, destination)) {
                        transit["ok"] = true;
                        transit["status"] = "transition_requested";
                        transit["source_level"] = source;
                        CommitRunTransfer(*choice, source, destination);
                        if (choice->zoneJob && !choice->zoneJob->testOnly)
                            AbyssTelemetry::recorder.Update([&](auto& r) {
                                r.Stage(choice->townEntry ? AbyssTelemetry::Start : AbyssTelemetry::Choose,
                                    runCharacterClass, AbyssTelemetry::Describe(*choice->zoneJob, choice->offerIndex));
                            });
                        runBossKillWitness.store(false, std::memory_order_release);
                        // Arm before the first census. The initial world callback
                        // can arrive before the player has changed rooms.
                        runClearRetry.store(zoneSlots[destination].kind == Pending::ZoneKind::Monster,
                            std::memory_order_release);
                        gheedQuotes.Clear();
                        ClearStarterQuotes();
                        UberMarket::Clear();
                        runStage.store(destination, std::memory_order_release);
                        if (UberArena(source)) SetUberEvent(game, 0, 0);
                        RetireEncounter(game, player, source);
                        if (choice->townEntry)
                            abyssEntryVoice.store(kAbyssVoicePending, std::memory_order_release);
                        runBossDamageCount = 0;
                        runDamageNativeLevel = 0;
                        runBossProjectileHits = 0;
                        runBossProjectileOriginal = runBossProjectileApplied = 0;
                        if (destination == 20) {
                            if (PortalArea(player, 20))
                                CompleteStarterEncounter(game, player);
                        } else if (zoneSlots[destination].configured &&
                            PortalArea(player, destination)) {
                            runPopulationReady[destination] =
                                zoneSlots[destination].kind != Pending::ZoneKind::Monster ||
                                runWholePopulationReady[destination].load(std::memory_order_acquire);
                            CompleteArenaEncounter(game, player, destination);
                        }
                        result = 0;
                        population["status"] = "transition_requested";
                    }
                    runArrivalLevel = 0;
                }
            }
        }
        if (result != 0 && choice->townEntry) CancelTownArm();
    }
    runArrivalLevel = 0;
    {
        std::lock_guard<std::mutex> lock(mutex);
        auto& receipt = portalReceipts.at(choice->id).second;
        receipt["selection"] = {{"arm", std::move(arm)}, {"roll", std::move(roll)},
            {"warp", std::move(transit)},
            {"population", std::move(population)},
            {"target_released", hadSelectedTarget}};
        receipt["status"] = result == 0 ? "transition_requested" :
            "transition_uncertain";
    }
    return result;
}

bool InstallClick(std::string& error) {
    if (originalClick && originalUseItem && originalUseBeltItem) {
        if (!hookPairReady.load(std::memory_order_acquire))
            error = "item-use/click callback protections could not be restored";
        return hookPairReady.load(std::memory_order_acquire);
    }
    if (!LabProfile::VerifyServer(error)) return false;
    HMODULE server = GetModuleHandleA("D2GAME.dll");
    if (!server) { error = "offline server is not loaded"; return false; }
    auto* table = reinterpret_cast<Entry*>(reinterpret_cast<BYTE*>(server) + kPacketTableRva);
    Entry* click = table + 0x13;
    Entry* use = table + 0x20;
    Entry* beltUse = table + 0x26;
    const BYTE* clickHandler = reinterpret_cast<const BYTE*>(server) + 0xD0910;
    const BYTE* useHandler = reinterpret_cast<const BYTE*>(server) + 0xCF730;
    const BYTE* beltUseHandler = reinterpret_cast<const BYTE*>(server) + 0xCF5B0;
    const BYTE clickSignature[] = {0x83,0x7c,0x24,0x08,0x09,0x74,0x08,0xb8,0x03,0,0,0};
    const BYTE useSignature[] = {0x51,0x83,0x7c,0x24,0x0c,0x0d,0x57};
    const BYTE beltUseSignature[] = {0x83,0xec,0x08,0x83,0x7c,0x24,0x10,0x0d,0x56,0x8b,0xf2};
    if (!Readable(click, sizeof(Entry)) || !Readable(use, sizeof(Entry)) ||
        !Readable(beltUse, sizeof(Entry)) ||
        !Readable(clickHandler, sizeof(clickSignature)) ||
        memcmp(clickHandler, clickSignature, sizeof(clickSignature)) ||
        !Readable(useHandler, sizeof(useSignature)) ||
        memcmp(useHandler, useSignature, sizeof(useSignature)) ||
        !Readable(beltUseHandler, sizeof(beltUseSignature)) ||
        memcmp(beltUseHandler, beltUseSignature, sizeof(beltUseSignature)) ||
        click->flag != 1 || use->flag != 1 || beltUse->flag != 1 ||
        reinterpret_cast<const BYTE*>(click->callback) != clickHandler ||
        reinterpret_cast<const BYTE*>(use->callback) != useHandler ||
        reinterpret_cast<const BYTE*>(beltUse->callback) != beltUseHandler) {
        error = "unrecognized S13 item-use or object-click callback"; return false;
    }
    const SIZE_T hookSpan = (0x26 - 0x13 + 1) * sizeof(Entry);
    DWORD priorProtection = 0;
    if (!VirtualProtect(click, hookSpan, PAGE_READWRITE, &priorProtection)) {
        error = "item-use/click callback protection denied"; return false;
    }
    originalClick = click->callback;
    originalUseItem = use->callback;
    originalUseBeltItem = beltUse->callback;
    const PVOID expectedClick = reinterpret_cast<PVOID>(originalClick);
    const PVOID expectedUse = reinterpret_cast<PVOID>(originalUseItem);
    const PVOID expectedBeltUse = reinterpret_cast<PVOID>(originalUseBeltItem);
    const PVOID priorClick = InterlockedCompareExchangePointer(
        reinterpret_cast<PVOID volatile*>(&click->callback),
        reinterpret_cast<PVOID>(ClickHook), expectedClick);
    PVOID priorUse = nullptr, priorBeltUse = nullptr;
    if (priorClick == expectedClick)
        priorUse = InterlockedCompareExchangePointer(
            reinterpret_cast<PVOID volatile*>(&use->callback),
            reinterpret_cast<PVOID>(UseInventoryItemHook), expectedUse);
    if (priorUse == expectedUse)
        priorBeltUse = InterlockedCompareExchangePointer(
            reinterpret_cast<PVOID volatile*>(&beltUse->callback),
            reinterpret_cast<PVOID>(UseBeltItemHook), expectedBeltUse);
    const bool installed = priorClick == expectedClick &&
        priorUse == expectedUse && priorBeltUse == expectedBeltUse;
    bool rollbackSucceeded = true;
    if (!installed) {
        if (priorBeltUse == expectedBeltUse)
            rollbackSucceeded &= InterlockedCompareExchangePointer(
                reinterpret_cast<PVOID volatile*>(&beltUse->callback), expectedBeltUse,
                reinterpret_cast<PVOID>(UseBeltItemHook)) ==
                reinterpret_cast<PVOID>(UseBeltItemHook);
        if (priorUse == expectedUse)
            rollbackSucceeded &= InterlockedCompareExchangePointer(
                reinterpret_cast<PVOID volatile*>(&use->callback), expectedUse,
                reinterpret_cast<PVOID>(UseInventoryItemHook)) ==
                reinterpret_cast<PVOID>(UseInventoryItemHook);
        if (priorClick == expectedClick)
            rollbackSucceeded &= InterlockedCompareExchangePointer(
                reinterpret_cast<PVOID volatile*>(&click->callback), expectedClick,
                reinterpret_cast<PVOID>(ClickHook)) ==
                reinterpret_cast<PVOID>(ClickHook);
    }
    DWORD ignored = 0;
    const bool protectionRestored =
        VirtualProtect(click, hookSpan, priorProtection, &ignored) != 0;
    if (!installed) {
        if (rollbackSucceeded) {
            originalClick = nullptr;
            originalUseItem = nullptr;
            originalUseBeltItem = nullptr;
        }
        error = rollbackSucceeded ?
            "cannot install all pinned item-use and object-click callbacks" :
            "item-use callback rollback incomplete; pass-through retained";
        return false;
    }
    if (!protectionRestored) {
        error = "item-use/click callback page protection restore failed";
        return false;
    }
    hookPairReady.store(true, std::memory_order_release);
    return true;
}


json RetireOwnedPortals(void* game, UnitAny* player, const Pending& request) {
    if (!ObservationTelemetry::MatchesContext(request.expectedEpoch, game, player) ||
        !player || player->dwUnitId != request.playerId ||
        !Readable(player->pPath, sizeof(Path)))
        return Failure("game epoch or player path changed");
    const int from = request.retireFrom;
    std::array<DWORD, 4> ids{};
    bool offered[255] = {};
    int selectedLevel = 0;
    size_t choices = 0;
    bool initialRetired = false;
    const std::uint64_t retirementSerial = request.runSerial ?
        request.runSerial : runActiveSerial;
    {
        std::lock_guard<std::mutex> lock(mutex);
        if (from != 1) {
            auto selected = selectedTriggerEpochBySource.find(from);
            if (selected == selectedTriggerEpochBySource.end() ||
                selected->second != request.expectedEpoch)
                return Failure("no owned choice selected from this arena in this game");
        }
        for (const auto& [id, pending] : ownedJobs) {
            if (!pending->completed || pending->expectedEpoch != request.expectedEpoch)
                continue;
            if (pending->triggerJob && retirementSerial &&
                pending->runSerial != retirementSerial)
                continue;
            auto receipt = portalReceipts.find(id);
            if (receipt == portalReceipts.end()) continue;
            const json& observed = receipt->second.second;
            if (from == 1 && pending->portalJob &&
                *pending->portalJob == std::make_pair(1, 20) &&
                observed.value("status", "") == "created") {
                if (ids[0] || !observed.contains("object_id") ||
                    !observed["object_id"].is_number_unsigned() ||
                    !observed.contains("return_object_id") ||
                    !observed["return_object_id"].is_number_unsigned())
                    return Failure("initial portal pair unverified");
                ids[0] = observed["object_id"].get<DWORD>();
                ids[1] = observed["return_object_id"].get<DWORD>();
            } else if (from == 20 && pending->portalJob &&
                *pending->portalJob == std::make_pair(1, 20) &&
                observed.value("status", "") == "retired") {
                initialRetired = true;
            } else if (from != 1 && pending->triggerJob && pending->triggerSource == from) {
                const int level = *pending->triggerJob;
                if (!IsRunArenaLevel(level) ||
                    offered[level] || choices == 3 || !observed.contains("object_id") ||
                    !observed["object_id"].is_number_unsigned())
                    return Failure("invalid owned choice ledger");
                offered[level] = true;
                ++choices;
                if (observed.value("status", "") == "transition_requested" &&
                    observed.contains("selection") && observed["selection"].is_object() &&
                    observed["selection"].contains("portal")) {
                    if (selectedLevel || observed["selection"].value("retired_trigger_id", json()) !=
                        observed["object_id"]) return Failure("selected trigger removal unverified");
                    const json& created = observed["selection"]["portal"];
                    if (!created.value("ok", false) || !created.contains("object_id") ||
                        !created["object_id"].is_number_unsigned() ||
                        !created.contains("return_object_id") ||
                        !created["return_object_id"].is_number_unsigned())
                        return Failure("selected portal pair unverified");
                    ids[0] = created["object_id"].get<DWORD>();
                    ids[1] = created["return_object_id"].get<DWORD>();
                    selectedLevel = level;
                } else {
                    // Receipts are keyed by nonce, not by choice ordering.
                    if (!ids[2]) ids[2] = observed["object_id"].get<DWORD>();
                    else if (!ids[3]) ids[3] = observed["object_id"].get<DWORD>();
                    else return Failure("more than two unselected choices");
                }
            }
        }
    }
    if (from == 1 ? !PortalArea(player, 20) :
        (!choices || !selectedLevel || !PortalArea(player, selectedLevel) ||
         (from == 20 && !initialRetired)))
        return Failure("player not in destination or round ledger incomplete");
    const size_t count = from == 1 ? 2 : choices + 1;
    std::array<UnitAny*, 4> units{};
    for (size_t index = 0; index < count; ++index) {
        if (!ids[index]) return Failure("owned portal ledger incomplete");
        for (size_t other = 0; other < index; ++other)
            if (ids[other] == ids[index]) return Failure("owned portal identities collide");
        units[index] = FindServerObject(game, ids[index]);
        if (!units[index] || !units[index]->pObjectPath ||
            !Readable(units[index]->pObjectPath, sizeof(ObjectPath)) ||
            !units[index]->pObjectPath->pRoom1 ||
            !Readable(units[index]->pObjectPath->pRoom1, sizeof(Room1)) ||
            !units[index]->pObjectPath->pRoom1->pRoom2 ||
            !Readable(units[index]->pObjectPath->pRoom1->pRoom2, sizeof(Room2)) ||
            !units[index]->pObjectPath->pRoom1->pRoom2->pLevel ||
            !Readable(units[index]->pObjectPath->pRoom1->pRoom2->pLevel, sizeof(Level)) ||
            units[index]->pObjectPath->pRoom1->pRoom2->pLevel->dwLevelNo !=
                (from == 1 ? (index == 0 ? 1 : 20) :
                 index == 1 ? selectedLevel : from))
            return Failure("owned portal unit missing or in unexpected area");
    }
    if (units[0]->dwOwnerType != UNIT_OBJECT || units[0]->dwOwnerId != ids[1] ||
        units[1]->dwOwnerType != UNIT_OBJECT || units[1]->dwOwnerId != ids[0])
        return Failure("reciprocal portal owner changed");
    // Only references to owned units need releasing; movement, combat and
    // unrelated targets do not prevent retirement.
    UnitAny* ownedTarget = nullptr;
    for (size_t index = 0; index < count; ++index)
        if (player->pPath->pTargetUnit == units[index]) ownedTarget = units[index];
    if (ownedTarget &&
        (player->pPath->dwTargetType != UNIT_OBJECT ||
         player->pPath->dwTargetId != ownedTarget->dwUnitId))
        return Failure("owned portal target identity changed");
    std::string error;
    if (!VerifiedPortalEntry(error)) return Failure(error);
    // Each mutation independently rechecks the pinned removal entry and client binding.
    if (!request.retireCommit)
        return {{"ok", true}, {"status", "ready"}, {"request_id", request.id},
            {"owned_objects", std::vector<DWORD>(ids.begin(), ids.begin() + count)},
            {"player_target_id", ownedTarget ? json(ownedTarget->dwUnitId) : json(nullptr)}};
    if (ownedTarget && !ReleaseSelectedTarget(player))
        return Failure("owned portal target release failed");
    json removed = json::array();
    for (size_t index = 0; index < count; ++index) {
        if (!RemoveOwnedObject(game, player, ids[index], units[index]))
            return {{"ok", false}, {"status", "uncertain"}, {"removed", removed},
                {"error", "owned unit changed or client removal failed during cleanup"}};
        removed.push_back(ids[index]);
        std::lock_guard<std::mutex> lock(mutex);
        choiceNames.erase(ids[index]);
        ForgetRunOwnedObject(game, ids[index], units[index]);
    }
    if (from == 1) {
        std::lock_guard<std::mutex> lock(mutex);
        for (const auto& [id, pending] : ownedJobs) {
            if (pending->completed && pending->expectedEpoch == request.expectedEpoch &&
                pending->portalJob && *pending->portalJob == std::make_pair(1, 20)) {
                auto receipt = portalReceipts.find(id);
                if (receipt != portalReceipts.end() &&
                    receipt->second.second.value("object_id", json()) == ids[0])
                    receipt->second.second["status"] = "retired";
            }
        }
    }
    return {{"ok", true}, {"status", "retired"}, {"request_id", request.id},
        {"removed", removed}, {"client_removals_queued", removed.size()}};
}

bool CaptureRunCharacterName(UnitAny* player, std::string& character);
json ArmRun(void* game, UnitAny* player, const Pending& request) {
    const int rootLevel = request.triggerJob.value_or(20);
    const bool supportedRoot = rootLevel == 20 || IsRunArenaLevel(rootLevel);
    if (!ObservationTelemetry::MatchesContext(request.expectedEpoch, game, player) ||
        !player || player->dwUnitId != request.playerId || !supportedRoot ||
        !(request.townEntry ? PortalArea(player, 1) : PortalArea(player, 20)) ||
        runGame.load(std::memory_order_acquire))
        return Failure("run must start in town or at its fresh root with the owning player");
    std::string error;
    std::string characterName;
    if (!CaptureRunCharacterName(player, characterName))
        return Failure("cannot capture safe character route-snapshot identity");
    if (!VerifiedPortalEntry(error) || !InstallChoiceNames(error))
        return Failure("run object or labels unavailable: " + error);
    const BYTE* mod = reinterpret_cast<const BYTE*>(GetModuleHandleA("ProjectDiablo.dll"));
    const BYTE mapSignature[] = {0x55,0x8b,0xec,0x6a,0xff};
    if (!mod || !Readable(mod + 0x38aa70, sizeof(mapSignature)) ||
        memcmp(mod + 0x38aa70, mapSignature, sizeof(mapSignature)) ||
        !ZoneResistanceReleaseApiReady(mod))
        return Failure("unrecognized native map-monster bindings");
    if (!ServerMonsters::PrepareRoomClear(error))
        return Failure("room-clear bindings unavailable: " + error);
    if (!PrepareWssBindings(error))
        return Failure("corruption bindings unavailable: " + error);
    if (!CombatTelemetry::ListenForRoguelikeKills(ServerSpawns::OnNaturalKill,
        ServerSpawns::ScaleRoguelikeDamage, error))
        return Failure("native death event unavailable: " + error);
    const std::uint64_t activeSerial = request.runSerial ?
        request.runSerial : ++runEntrySerial;
    json retired = json::array();
    if (!request.townEntry) {
        Pending retire = request;
        retire.retireJob = true;
        retire.retireFrom = 1;
        retire.retireCommit = true;
        json result = RetireOwnedPortals(game, player, retire);
        if (!result.value("ok", false)) {
            CombatTelemetry::StopRoguelikeKills();
            return Failure("initial town/Tower portal pair not safely retired");
        }
        retired = result["removed"];
    }
    depthSession.BeginRun(depthMagic, depthMagicActive);
    runActiveSerial = activeSerial;
    runCharacterName = std::move(characterName);
    runCharacterClass = player->dwTxtFileNo;
    runPlayer = player;
    runDeathHandled.store(false, std::memory_order_release);
    runEpoch = request.expectedEpoch;
    runRootLevel = rootLevel;
    runStage.store(rootLevel, std::memory_order_release);
    runStarterSettled.store(false, std::memory_order_release);
    runBossKillWitness.store(false, std::memory_order_release);
    runClearRetry.store(false, std::memory_order_release);
    runChoicePlacementPending.store(false, std::memory_order_release);
    runArrivalLevel = 0;
    abyssEntryVoice.store(0, std::memory_order_release);
    pendingPortalSound.store(0);
    lastPortalSound.store(0);
    runKillLootLedger.fill(0);
    runKillLootLedgerLevel = 0;
    urnChampionPacks = {}; // New game, including snapshot resume: never restore unit pointers.
    fallenPulseLevel.store(0, std::memory_order_release);
    runRetiredDestinations.fill(false);
    runCleared.fill(false);
    runRouteNext.fill(-1);
    runRouteParent.fill(-1);
    runSetPieces.reset();
    runResume = {};
    {
        std::lock_guard<std::mutex> lock(mutex);
        selectedTriggerEpochBySource.clear();
    }
    runPopulationReady.fill(false);
    for (auto& ready : runWholePopulationReady) ready.store(false, std::memory_order_relaxed);
    runEncounters.fill(0);
    runBossUnit.fill(0);
    runBossDefeats.fill({});
    runBossDamageCount = 0;
    runScaledHits = 0;
    runScaledMissileHits = 0;
    hitBefore.fill(0);
    hitAfter.fill(0);
    runBossProjectileHits = 0;
    runBossProjectileOriginal = runBossProjectileApplied = 0;
    runRejectedMissileOwners = 0;
    runObservedMissileDamage = 0;
    runOtherAttackerDamage = 0;
    runMissileDamageSample = {};
    runDamageNativeLevel = 0;
    runShrineIds.fill({});
    runClearRewardIds.fill({});
    lastGoldRoll = {};
    naturalEquipmentCalls = naturalEquipmentForced = naturalEquipmentRejected = 0;
    naturalEquipmentQuality = naturalEquipmentBase = 0;
    observedAkaraPerms = observedAkaraPotions = 0;
    observedAkaraTrade = false;
    filteredAkaraPotions = 0;
    marketEquipmentDiagnostic = {};
    runChestIds.fill({});
    runChestRewardIds.fill({});
    runChestRewardCounts.fill({});
    runChestSettled.fill({});
    runChestUniqueIds.fill({});
    runChestUniqueCounts.fill(0);
    runError.clear();
    runGame.store(game, std::memory_order_release);
    return {{"ok", true}, {"status", "armed"}, {"request_id", request.id},
        {"source", "offline_server"},
        {"source_level", request.townEntry ? request.triggerSource : 20},
        {"root_level", runRootLevel}, {"run_serial", runActiveSerial},
        {"initial_portals_removed", std::move(retired)}};
}
bool ReservePortalNonce(const std::string& id, const std::string& fingerprint, json receipt);
void RememberOwned(const std::shared_ptr<Pending>& pending);
bool CaptureRunCharacterName(UnitAny* player, std::string& character) {
    if (!player || !player->pPlayerData ||
        !Readable(player->pPlayerData, 0xA0)) return false;
    const char* name = player->pPlayerData->szName;
    const size_t length = strnlen_s(name, sizeof(player->pPlayerData->szName));
    if (!length || length >= sizeof(player->pPlayerData->szName)) return false;
    for (size_t i = 0; i < length; ++i) {
        const char c = name[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '_' || c == '-')) return false;
    }
    character.assign(name, length);
    return true;
}
bool GameDirectory(std::string& directory) {
    char executable[MAX_PATH] = {};
    const DWORD size = GetModuleFileNameA(nullptr, executable, MAX_PATH);
    if (!size || size >= MAX_PATH) return false;
    directory.assign(executable, size);
    const size_t slash = directory.find_last_of("\\/");
    if (slash == std::string::npos) return false;
    directory.resize(slash + 1);
    return true;
}
bool RunSnapshotPath(const std::string& character, std::string& path) {
    std::string directory;
    if (character.empty() || !GameDirectory(directory)) return false;
    path = directory + "roguelike-route-" + character + ".json";
    return path.size() < MAX_PATH;
}
bool RunSnapshotPath(UnitAny* player, std::string& path) {
    std::string character;
    return CaptureRunCharacterName(player, character) &&
        RunSnapshotPath(character, path);
}
bool DeleteRunSnapshot(UnitAny* player, std::string& error) {
    std::string path;
    if (!RunSnapshotPath(player, path)) {
        error = "cannot derive a safe character route-snapshot path";
        return false;
    }
    if (!DeleteFileA(path.c_str())) {
        const DWORD code = GetLastError();
        if (code != ERROR_FILE_NOT_FOUND && code != ERROR_PATH_NOT_FOUND) {
            error = "cannot remove saved route snapshot";
            return false;
        }
    }
    error.clear();
    return true;
}
bool SnapshotInteger(const json& object, const char* key, int minimum,
    int maximum, int& value) {
    if (!object.is_object() || !object.contains(key)) return false;
    const json& field = object.at(key);
    if (!field.is_number_integer() && !field.is_number_unsigned()) return false;
    try {
        const int64_t parsed = field.get<int64_t>();
        if (parsed < minimum || parsed > maximum) return false;
        value = static_cast<int>(parsed);
        return true;
    } catch (...) {
        return false;
    }
}
bool SnapshotDword(const json& object, const char* key, DWORD& value) {
    if (!object.is_object() || !object.contains(key)) return false;
    const json& field = object.at(key);
    try {
        if (field.is_number_unsigned()) {
            const std::uint64_t parsed = field.get<std::uint64_t>();
            if (parsed > UINT32_MAX) return false;
            value = static_cast<DWORD>(parsed);
            return true;
        }
        if (!field.is_number_integer()) return false;
        const std::int64_t parsed = field.get<std::int64_t>();
        if (parsed < 0 || static_cast<std::uint64_t>(parsed) > UINT32_MAX)
            return false;
        value = static_cast<DWORD>(parsed);
        return true;
    } catch (...) {
        return false;
    }
}
json AffixSnapshot(const RoguelikeAffixes::Roll& roll) {
    const unsigned total = roll.statCount + roll.convertedCount;
    if (roll.count > roll.modifiers.size() || total > roll.stats.size()) return nullptr;
    json modifiers = json::array();
    json stats = json::array();
    for (unsigned i = 0; i < roll.count; ++i)
        modifiers.push_back(roll.modifiers[i].id);
    for (unsigned i = 0; i < total; ++i) {
        const auto& stat = roll.stats[i];
        stats.push_back({{"map_stat", stat.mapStat}, {"layer", stat.layer},
            {"category", stat.category}, {"value", stat.value}});
    }
    return {{"quality", static_cast<int>(roll.quality)},
        {"modifiers", std::move(modifiers)}, {"stats", std::move(stats)},
        {"area_level", roll.areaLevel}, {"density_percent", roll.densityPercent},
        {"magic_find", roll.magicFind},
        {"monster_health_percent", roll.monsterHealthPercent}, {"deep_roll", roll.deepRoll}};
}
bool ReadAffixSnapshot(const json& value, RoguelikeAffixes::Roll& roll) {
    int quality, areaLevel, density, magicFind, health;
    if (!value.is_object() ||
        !SnapshotInteger(value, "quality", 0, 2, quality) ||
        !SnapshotInteger(value, "area_level", 0, 99, areaLevel) ||
        !SnapshotInteger(value, "density_percent", -100, 5000, density) ||
        !SnapshotInteger(value, "magic_find", 0, 10000, magicFind) ||
        !SnapshotInteger(value, "monster_health_percent", -100, 10000, health) ||
        !value.contains("modifiers") || !value["modifiers"].is_array() ||
        value["modifiers"].size() > roll.modifiers.size() ||
        !value.contains("stats") || !value["stats"].is_array() ||
        value["stats"].size() > roll.stats.size()) return false;
    if (value.contains("deep_roll") && !value["deep_roll"].is_boolean()) return false;
    roll.deepRoll = value.value("deep_roll", false);
    roll.quality = static_cast<RoguelikeAffixes::Quality>(quality);
    roll.count = static_cast<unsigned>(value["modifiers"].size());
    for (unsigned i = 0; i < roll.count; ++i) {
        int id;
        if (!SnapshotInteger(
                json{{"value", value["modifiers"][i]}}, "value", 0, kZoneAreaAffix, id))
            return false;
        roll.modifiers[i].id = static_cast<unsigned>(id);
    }
    roll.statCount = static_cast<unsigned>(value["stats"].size());
    for (unsigned i = 0; i < roll.statCount; ++i) {
        const json& stat = value["stats"][i];
        int mapStat, layer, category, statValue;
        if (!SnapshotInteger(stat, "map_stat", 0, 65535, mapStat) ||
            !SnapshotInteger(stat, "layer", 0, 65535, layer) ||
            !SnapshotInteger(stat, "category", 0, 65535, category) ||
            !SnapshotInteger(stat, "value", INT_MIN, INT_MAX, statValue))
            return false;
        roll.stats[i] = {static_cast<unsigned>(mapStat),
            static_cast<unsigned>(layer), static_cast<unsigned>(category),
            statValue};
    }
    roll.areaLevel = areaLevel;
    roll.densityPercent = density;
    roll.magicFind = magicFind;
    roll.monsterHealthPercent = health;
    return true;
}
bool ValidLabEncounter(const json& options, int depth) {
    if (!options.is_object() || options.empty()) return false;
    int hunters = -1, mercs = -1;
    for (auto it = options.begin(); it != options.end(); ++it) {
        const auto& key = it.key();
        if (key == "fortified" || key == "champion") {
            if (!it->is_boolean()) return false;
            continue;
        }
        int number;
        const int limit = key == "hunters" ? 2 : key == "mercenaries" ? 10 :
            key == "company" ? 5 : (key == "first" || key == "second") ? 6 : -1;
        if (limit < 0 || !SnapshotInteger(options, key.c_str(), 0, limit, number)) return false;
        if (key == "hunters") hunters = number;
        if (key == "mercenaries") mercs = number;
    }
    return (hunters <= 0 || depth >= 51) && (mercs <= 0 || depth >= 80) &&
        (!options.contains("first") || hunters > 0) &&
        (!options.contains("second") || hunters == 2) &&
        (!options.contains("company") || mercs >= (options["company"] == 5 ? 2 : 1));
}
json ZoneSnapshot(const Pending::Zone& zone, bool cleared,
    const RoguelikeLoot::ChestProgress& chestSettled,
    const std::array<int, RoguelikeLoot::kMaximumChestUniqueIds>& chestUniqueIds,
    unsigned chestUniqueCount) {
    json chests = json::array();
    for (bool settled : chestSettled) chests.push_back(settled);
    json uniqueIds = json::array();
    for (unsigned i = 0; i < chestUniqueCount; ++i)
        uniqueIds.push_back(chestUniqueIds[i]);
    json monsterClasses = json::array();
    for (unsigned i = 0; i < zone.monsterClassCount; ++i)
        monsterClasses.push_back(zone.monsterClasses[i]);
    json forgeEffects = json::array();
    for (unsigned index = 0; index < zone.forgeCount; ++index)
        forgeEffects.push_back(zone.forgeEffects[index]);
    json result = {{"level", zone.level}, {"class_id", zone.classId},
        {"monster_level", zone.monsterLevel}, {"density", zone.density},
        {"density_baseline", zone.densityBaseline},
        {"magic_find", zone.magicFind}, {"depth", zone.depth},
        {"absolute_depth", zone.absoluteDepth}, {"kind", static_cast<int>(zone.kind)},
        {"reward", static_cast<int>(zone.reward)},
        {"other_shrine", zone.otherShrine},
        {"second_other_shrine", zone.secondOtherShrine},
        {"boss_superunique_id", zone.bossSuperuniqueId},
        {"boss_formation", zone.bossFormation.Extras()},
        {"uber_tier", zone.uberTier},
        {"boss_death_loot_paid", zone.bossDeathLootPaid},
        {"boss_rewards_paid", zone.bossRewardsPaid},
        {"loot_scale_bp", zone.lootScaleBP},
        {"replay_combat", zone.replayCombat},
        {"monster_classes", std::move(monsterClasses)},
        {"test_only", zone.testOnly}, {"cleared", cleared},
        {"chest_settled", std::move(chests)},
        {"chest_unique_ids", std::move(uniqueIds)},
        {"forge_effects", std::move(forgeEffects)},
        {"forge_selection", zone.forgeSelection},
        {"forge_token_dropped", zone.forgeTokenDropped},
        {"forge_token_id", zone.forgeTokenId},
        {"affixes", AffixSnapshot(zone.affixes)}};
    if (zone.bossFormation.Extras()) {
        result["boss_second"] = zone.bossFormation.second;
        result["boss_third"] = zone.bossFormation.third;
    }
    if (!zone.encounter.is_null()) result["lab_encounter"] = zone.encounter;
    if (zone.kind == Pending::ZoneKind::Merchant) {
        result["market_act"] = zone.marketAct;
        result["essence_stocked"] = zone.essenceStocked;
        result["uber_sold"] = zone.uberSold;
        result["gheed_sold"] = zone.gheedSold;
        if (zone.merchantRoleOverride) result["merchant_roles"] = zone.merchantRoleClasses;
    }
    if (zone.kind == Pending::ZoneKind::Imbue) result["imbue_spent"] = zone.imbueSpent;
    if (zone.kind == Pending::ZoneKind::Malus) {
        result["malus_guard_dead"] = zone.malusGuardDead;
        result["malus_claimed"] = zone.malusClaimed;
    }
    if (zone.kind == Pending::ZoneKind::TreasureFallen) {
        result["fallen_count"] = zone.fallenCount;
        result["fallen_half_mask"] = zone.fallenHalfMask;
        result["fallen_killed_mask"] = zone.fallenKilledMask;
    }
    if (ImmediateThreeChoices(zone.kind)) result["legacy_summit"] = zone.legacySummit;
    if (zone.kind == Pending::ZoneKind::Armory)
        result["armory_remaining"] = zone.armoryRemaining;
    if (zone.kind == Pending::ZoneKind::EvilUrns)
        result["urn_opened"] = zone.urnOpened;
    if (zone.urnClearedMask) result["urn_cleared_mask"] = zone.urnClearedMask;
    return result;
}
bool ReadArmoryRacks(const json& racks, std::array<int, kArmoryRackCount>& remaining) {
    // Old rooms had four columns per row. Fold adjacent columns together;
    // a spent or partially paid rack must never become a fresh claim on reload.
    const bool legacy = racks.size() == 8;
    if (!racks.is_array() || (!legacy && racks.size() != 4 && racks.size() != remaining.size())) return false;
    remaining.fill(0);
    for (size_t i = 0; i < racks.size(); ++i) {
        int64_t balance = 0;
        if (!Integer(racks[i], -1, legacy ? 5 : 1, balance)) return false;
        if (!legacy) remaining[i] = static_cast<int>(balance);
        else if (balance) remaining[i / 2] = -1;
    }
    return true;
}
bool ReadBossPayouts(const json& value, Pending::Zone& zone) {
    const auto trophy = value.find("boss_death_loot_paid");
    const auto rewards = value.find("boss_rewards_paid");
    if ((trophy != value.end() && !trophy->is_boolean()) ||
        (rewards != value.end() && !rewards->is_boolean())) return false;
    zone.bossDeathLootPaid = trophy != value.end() && trophy->get<bool>();
    // Older snapshots only recorded scripted payouts, which require the primary's death.
    zone.bossRewardsPaid = rewards == value.end() ? zone.bossDeathLootPaid : rewards->get<bool>();
    if (!BossZone(zone.kind)) return !zone.bossDeathLootPaid && !zone.bossRewardsPaid;
    return !zone.bossDeathLootPaid || RoguelikeBosses::DropsScriptedLootOnDeath(zone.classId);
}
bool ReadZoneSnapshot(const json& value, int expectedLevel, int legacyDepth,
    RunResumeState& checkpoint) {
    auto& zone = checkpoint.zone;
    auto& cleared = checkpoint.rootCleared;
    auto& chestSettled = checkpoint.chestSettled;
    auto& chestUniqueIds = checkpoint.chestUniqueIds;
    auto& chestUniqueCount = checkpoint.chestUniqueCount;
    int kind, reward, otherShrine, secondOtherShrine, bossId;
    int level, classId, monsterLevel, density, magicFind, depth, densityBaseline;
    if (!value.is_object() ||
        !SnapshotInteger(value, "level", expectedLevel, expectedLevel, level) ||
        !SnapshotInteger(value, "class_id", 0, 32767, classId) ||
        !SnapshotInteger(value, "monster_level", 1, 99, monsterLevel) ||
        !SnapshotInteger(value, "density", 0, 65535, density) ||
        !SnapshotInteger(value, "magic_find", 0, 10000, magicFind) ||
        !SnapshotInteger(value, "depth", legacyDepth ? 0 : 1, (std::max)(99, legacyDepth), depth) ||
        !SnapshotInteger(value, "kind", 0, static_cast<int>(Pending::ZoneKind::TreasureFallen), kind) ||
        !SnapshotInteger(value, "reward", 0, 5, reward) ||
        !SnapshotInteger(value, "other_shrine", 0, 255, otherShrine) ||
        !SnapshotInteger(value, "second_other_shrine", 0, 255,
            secondOtherShrine) ||
        !SnapshotInteger(value, "boss_superunique_id", -1, 32767, bossId) ||
        !value.contains("cleared") || !value["cleared"].is_boolean() ||
        !value.contains("test_only") || !value["test_only"].is_boolean() ||
        !value.contains("chest_settled") ||
        !value["chest_settled"].is_array() ||
        (value["chest_settled"].size() != chestSettled.size() &&
            (!legacyDepth || value["chest_settled"].size() != 3)) ||
        !value.contains("affixes")) return false;
    // Missing payout history is only meaningful in pre-checkpoint formats.
    if (!legacyDepth && (!value.contains("chest_unique_ids") ||
        !value.contains("boss_death_loot_paid") || !value.contains("boss_rewards_paid")))
        return false;
    if (kind == static_cast<int>(Pending::ZoneKind::Imbue)) {
        const auto spent = value.find("imbue_spent");
        if (spent == value.end() || !spent->is_boolean() || classId != 5 || density || magicFind)
            return false;
        zone.imbueSpent = spent->get<bool>();
    }
    if (kind == static_cast<int>(Pending::ZoneKind::Malus)) {
        const auto dead = value.find("malus_guard_dead"), claimed = value.find("malus_claimed");
        if (classId != 5 || density || magicFind || dead == value.end() || !dead->is_boolean() ||
            claimed == value.end() || !claimed->is_boolean()) return false;
        zone.malusGuardDead = dead->get<bool>();
        zone.malusClaimed = claimed->get<bool>();
        if (zone.malusClaimed && !zone.malusGuardDead) return false;
    }
    if (kind == static_cast<int>(Pending::ZoneKind::TreasureFallen)) {
        int count, half, killed;
        if (classId != 5 || density || magicFind ||
            !SnapshotInteger(value, "fallen_count", 0, 3, count) || count == 1 ||
            (!count && value["cleared"].get<bool>()) ||
            !SnapshotInteger(value, "fallen_half_mask", 0, (1 << count) - 1, half) ||
            !SnapshotInteger(value, "fallen_killed_mask", 0, (1 << count) - 1, killed)) return false;
        zone.fallenCount = count;
        zone.fallenHalfMask = half;
        zone.fallenKilledMask = killed;
    }
    if (kind == static_cast<int>(Pending::ZoneKind::Armory)) {
        const auto racks = value.find("armory_remaining");
        if (classId != 5 || density || magicFind || racks == value.end() ||
            !ReadArmoryRacks(*racks, zone.armoryRemaining)) return false;
    }
    if (kind == static_cast<int>(Pending::ZoneKind::EvilUrns)) {
        const auto opened = value.find("urn_opened");
        int mask = 0;
        if (value.contains("urn_cleared_mask") &&
            !SnapshotInteger(value, "urn_cleared_mask", 0, (1 << zone.urnOpened.size()) - 1, mask)) return false;
        zone.urnClearedMask = mask;
        if (opened == value.end() || !opened->is_array() ||
            opened->size() != zone.urnOpened.size() || classId != 5 ||
            density || magicFind) return false;
        for (unsigned i = 0; i < zone.urnOpened.size(); ++i) {
            if (!(*opened)[i].is_boolean()) return false;
            zone.urnOpened[i] = (*opened)[i].get<bool>();
            if (!zone.urnOpened[i] && (zone.urnClearedMask & (1u << i))) return false;
        }
    }
    zone.forgeEffects.fill(0);
    zone.forgeObjectIds.fill(0);
    zone.forgeCount = 0;
    zone.forgeSelection = -1;
    zone.forgeTokenDropped = false;
    zone.forgeTokenId = 0;
    const bool hasForgeState = value.contains("forge_effects") ||
        value.contains("forge_selection") ||
        value.contains("forge_token_dropped") ||
        value.contains("forge_token_id");
    if (hasForgeState) {
        if (!value.contains("forge_effects") ||
            !value["forge_effects"].is_array() ||
            value["forge_effects"].size() > zone.forgeEffects.size() ||
            !SnapshotInteger(value, "forge_selection", -1,
                RoguelikeProgression::forgeEffectCount - 1,
                zone.forgeSelection) ||
            !value.contains("forge_token_dropped") ||
            !value["forge_token_dropped"].is_boolean() ||
            !SnapshotDword(value, "forge_token_id",
                zone.forgeTokenId)) return false;
        zone.forgeTokenDropped =
            value["forge_token_dropped"].get<bool>();
        zone.forgeCount = static_cast<unsigned>(
            value["forge_effects"].size());
        for (unsigned index = 0; index < zone.forgeCount; ++index) {
            int effect;
            if (!SnapshotInteger(json{{"value", value["forge_effects"][index]}},
                    "value", 0,
                    RoguelikeProgression::forgeEffectCount - 1, effect))
                return false;
            zone.forgeEffects[index] = static_cast<std::uint8_t>(effect);
            if (std::find(zone.forgeEffects.begin(),
                    zone.forgeEffects.begin() + index,
                    zone.forgeEffects[index]) !=
                zone.forgeEffects.begin() + index) return false;
        }
    }
    if ((kind == static_cast<int>(Pending::ZoneKind::Forge) &&
            (classId != 5 || density != 0)) ||
        (kind != static_cast<int>(Pending::ZoneKind::Forge) &&
            (zone.forgeCount || zone.forgeSelection != -1 ||
             zone.forgeTokenDropped || zone.forgeTokenId)) ||
        (zone.forgeSelection >= 0 &&
            std::find(zone.forgeEffects.begin(),
                zone.forgeEffects.begin() + zone.forgeCount,
                static_cast<std::uint8_t>(zone.forgeSelection)) ==
                zone.forgeEffects.begin() + zone.forgeCount) ||
        (zone.forgeTokenDropped != (zone.forgeTokenId != 0)) ||
        (zone.forgeTokenDropped && zone.forgeSelection < 0))
        return false;
    if (value.contains("density_baseline")) {
        if (!SnapshotInteger(value, "density_baseline", 0, 100000,
                densityBaseline)) return false;
    } else {
        densityBaseline =
            kind == static_cast<int>(Pending::ZoneKind::Monster) &&
            !value["test_only"].get<bool>() ? 1600 : density;
    }
    chestSettled.fill(false); // Through v0.8.49 only the first three slots existed.
    for (unsigned i = 0; i < value["chest_settled"].size(); ++i) {
        if (!value["chest_settled"][i].is_boolean()) return false;
        chestSettled[i] = value["chest_settled"][i].get<bool>();
    }
    chestUniqueIds.fill(0);
    chestUniqueCount = 0;
    if (value.contains("chest_unique_ids")) {
        const json& savedIds = value["chest_unique_ids"];
        if (!savedIds.is_array() || savedIds.size() > chestUniqueIds.size())
            return false;
        for (const json& savedId : savedIds) {
            int uniqueId;
            if (!SnapshotInteger(json{{"value", savedId}},
                    "value", 0, 32767, uniqueId)) return false;
            chestUniqueIds[chestUniqueCount++] = uniqueId;
        }
    }
    zone.level = level;
    zone.classId = classId;
    zone.monsterLevel = monsterLevel;
    zone.density = density;
    zone.densityBaseline = densityBaseline;
    zone.magicFind = magicFind;
    zone.depth = depth;
    zone.kind = static_cast<Pending::ZoneKind>(kind);
    zone.reward = static_cast<Pending::RewardFocus>(reward);
    zone.testOnly = value["test_only"].get<bool>();
    if (zone.kind == Pending::ZoneKind::Merchant) {
        if (value.contains("uber_sold")) {
            if (!value["uber_sold"].is_boolean()) return false;
            zone.uberSold = value["uber_sold"].get<bool>();
        }
        if (value.contains("essence_stocked")) {
            if (!value["essence_stocked"].is_boolean()) return false;
            zone.essenceStocked = value["essence_stocked"].get<bool>();
        }
        if (value.contains("gheed_sold")) {
            int sold = 0;
            if (!SnapshotInteger(value, "gheed_sold", 0, RoguelikeGheed::kSoldOut, sold)) return false;
            zone.gheedSold = static_cast<unsigned>(sold);
        }
        if (value.contains("merchant_roles")) {
            std::string error;
            if (!zone.testOnly || !value.contains("market_act") ||
                !ServerSpawns::ParseTestMerchantRoles(value, zone.kind, zone, error)) return false;
        } else if (legacyDepth && !value.contains("market_act")) {
            zone.marketAct = 1 + level % 5; // Stable migration for pre-town routes.
        } else if (!SnapshotInteger(value, "market_act", 1, 5, zone.marketAct)) return false;
    }
    zone.monsterClasses.fill(0);
    zone.monsterClassCount = 0;
    if (zone.kind == Pending::ZoneKind::Monster) {
        if (value.contains("monster_classes")) {
            const json& classes = value["monster_classes"];
            if (!classes.is_array() || classes.empty() ||
                classes.size() > zone.monsterClasses.size()) return false;
            for (const json& savedClass : classes) {
                int monsterClass;
                if (!SnapshotInteger(json{{"value", savedClass}},
                        "value", 0, 32767, monsterClass)) return false;
                if ((!zone.monsterClassCount && monsterClass != classId) ||
                    std::find(zone.monsterClasses.begin(),
                        zone.monsterClasses.begin() + zone.monsterClassCount,
                        monsterClass) != zone.monsterClasses.begin() +
                            zone.monsterClassCount) return false;
                zone.monsterClasses[zone.monsterClassCount++] = monsterClass;
            }
        } else {
            zone.monsterClasses[0] = classId;
            zone.monsterClassCount = 1;
        }
    } else if (value.contains("monster_classes") &&
        (!value["monster_classes"].is_array() ||
         !value["monster_classes"].empty())) return false;
    zone.otherShrine = static_cast<BYTE>(otherShrine);
    zone.secondOtherShrine = static_cast<BYTE>(secondOtherShrine);
    zone.bossSuperuniqueId = bossId;
    if (ImmediateThreeChoices(zone.kind)) {
        // Snapshots predating randomized layouts used fixed event maps.
        const auto saved = value.find("legacy_summit");
        if (saved != value.end() && !saved->is_boolean()) return false;
        zone.legacySummit = saved == value.end() || saved->get<bool>();
        if ((zone.legacySummit || NeedsExtendedSlot(zone.kind)) &&
            !ServerSpawns::EventMapBound(level, zone.kind, zone.legacySummit)) return false;
    }
    if (legacyDepth) {
        // An explicit lab balance override never advanced the run by extra floors.
        if (!depth && (!zone.testOnly || LabProfile::Port() <= 0)) return false;
        if (depth > 99 && (zone.testOnly || depth != legacyDepth)) return false;
        zone.absoluteDepth = zone.testOnly ? legacyDepth : (std::max)(legacyDepth, depth);
        if (!zone.testOnly || !depth) zone.depth = (std::min)(99, zone.absoluteDepth);
    } else if (!SnapshotInteger(value, "absolute_depth", 1, INT_MAX, zone.absoluteDepth) ||
        (!zone.testOnly && depth != (std::min)(99, zone.absoluteDepth))) {
        return false;
    }
    cleared = value["cleared"].get<bool>();
    if (kind == static_cast<int>(Pending::ZoneKind::Forge) &&
        cleared && !zone.forgeCount) return false;
    // A noncombat clear means entry progress. Its remaining actors and exits
    // still need reconstruction from the saved per-claim ledgers.
    zone.resumeCleared = cleared &&
        (zone.kind == Pending::ZoneKind::Monster || BossZone(zone.kind));
    if (value.contains("loot_scale_bp") && !SnapshotInteger(value, "loot_scale_bp", 0,
            RoguelikeLoot::ZoneLootScaleBP(1), zone.lootScaleBP)) return false;
    if (zone.lootScaleBP && (zone.kind != Pending::ZoneKind::Monster ||
            zone.lootScaleBP < 2000)) return false;
    if (value.contains("boss_formation") || value.contains("boss_second") || value.contains("boss_third")) {
        int formation;
        if (!SnapshotInteger(value, "boss_formation", 0, 2, formation)) return false;
        if (value.contains("boss_second") || value.contains("boss_third")) {
            if (!formation || !SnapshotInteger(value, "boss_second", 0, 32767, zone.bossFormation.second) ||
                !SnapshotInteger(value, "boss_third", -1, 32767, zone.bossFormation.third)) return false;
        } else if (formation) {
            // v0.8.80 only stored the two fixed encounter codes.
            if (formation == 1 && classId == 156) zone.bossFormation = {544, -1};
            else if (formation == 2 && classId == 243) zone.bossFormation = {243, 243};
            else return false;
        }
        if (zone.bossFormation.Extras() != static_cast<unsigned>(formation) ||
            (formation && !BossZone(zone.kind)) ||
            !RoguelikeBosses::ValidFormation(zone.bossFormation, zone.absoluteDepth,
                zone.classId, zone.bossSuperuniqueId)) return false;
    }
    if (value.contains("lab_encounter")) {
        if (!zone.testOnly || LabProfile::Port() <= 0 || zone.kind != Pending::ZoneKind::Monster ||
            !ValidLabEncounter(value["lab_encounter"], zone.absoluteDepth)) return false;
        zone.encounter = value["lab_encounter"];
    }
    if (value.contains("uber_tier") &&
        !SnapshotInteger(value, "uber_tier", 0, 2, zone.uberTier)) return false;
    if (zone.uberTier && (!BossZone(zone.kind) ||
        !RoguelikeUber::Destination(zone.level, classId) ||
        !RoguelikeUber::ValidTier(classId, zone.uberTier))) return false;
    if (!ReadBossPayouts(value, zone)) return false;
    if (value.contains("replay_combat")) {
        if (!value["replay_combat"].is_boolean()) return false;
        zone.replayCombat = value["replay_combat"].get<bool>();
        if (zone.replayCombat && (cleared ||
            (zone.kind != Pending::ZoneKind::Monster && !BossZone(zone.kind)))) return false;
    }
    if (!ReadAffixSnapshot(value["affixes"], zone.affixes)) return false;
    if (zone.kind == Pending::ZoneKind::Monster &&
        !ValidOrdinaryDensity(zone)) return false;
    return true;
}
bool FreshRunArenaAvailable(UnitAny* player, int level) {
    return IsRunArenaLevel(level) && !runUsedAreas[level] &&
        !zoneSlots[level].configured && !runRetiredDestinations[level] &&
        TargetUnused(player, level);
}
int NextAbsoluteDepth() {
    const int level = runStage.load(std::memory_order_acquire);
    if (level == 20) return 2;
    const auto& slot = zoneSlots[level];
    const int depth = slot.absoluteDepth ? slot.absoluteDepth : slot.depth;
    return depth == INT_MAX ? INT_MAX : depth + 1;
}
unsigned NextOfferDepth() {
    return (std::min)(NextAbsoluteDepth(), 99);
}
std::array<bool, 255> OfferedDestinations(int source) {
    std::array<bool, 255> offered{};
    if (LabProfile::Port() <= 0) return offered;
    std::lock_guard<std::mutex> lock(mutex);
    for (const auto& [id, job] : ownedJobs) {
        if (!job->completed || !job->triggerJob || job->triggerSource != source ||
            job->runSerial != runActiveSerial || job->expectedEpoch != runEpoch)
            continue;
        const auto receipt = portalReceipts.find(id);
        if (receipt != portalReceipts.end() &&
            receipt->second.second.value("status", "") == "created")
            offered[*job->triggerJob] = true;
    }
    return offered;
}
json CreateTestPortal(void* game, UnitAny* player, Pending& request) {
    if (!request.zoneJob || !request.zoneJob->testOnly ||
        !ActiveTestPortalSource(game, player, request))
        return Failure(runError.empty() ? "test portal requires the active run arena" : runError);
    const int source = request.triggerSource;
    const int target = *request.triggerJob;
    {
        std::lock_guard<std::mutex> lock(mutex);
        const auto selected = selectedTriggerEpochBySource.find(source);
        if (selected != selectedTriggerEpochBySource.end() && selected->second == runEpoch)
            return Failure("source choice was already selected");
    }
    if (NeedsExtendedSlot(request.zoneJob->kind) && target < 138)
        return Failure("event requires an extended arena");
    const bool reusable = ReusableArena(target);
    if ((!reusable && !FreshRunArenaAvailable(player, target)) || OfferedDestinations(source)[target])
        return Failure("test portal destination is unavailable or already offered");
    if ((reusable || SummitEvent(request.zoneJob->kind)) &&
        !ServerSpawns::TestEventDestinationAvailable(player, *request.zoneJob))
        return Failure("test zone requires a compatible layout and available onward destinations");
    RunLayout layout{};
    if (!PlanClearChoices(D2COMMON_GetRoomFromUnit(player), player, layout))
        return Failure("no reachable unoccupied test portal tile");
    auto& zone = *request.zoneJob;
    if (!zone.absoluteDepth) zone.absoluteDepth = NextAbsoluteDepth();
    zone.depth = (std::min)(99, zone.absoluteDepth);
    if (!RoguelikeBosses::ValidFormation(zone.bossFormation, zone.absoluteDepth,
            zone.classId, zone.bossSuperuniqueId))
        return Failure("formations require act bosses at depth 60 (pair) or 80 (trio)");
    if (!zone.encounter.is_null() && !ValidLabEncounter(zone.encounter, zone.absoluteDepth))
        return Failure("invalid encounter options or depth below Nemesis (51) or mercenary (80) minimum");
    json created = CreateTrigger(game, player, request, &layout.portals[0],
        layout.portalRooms[0] ? layout.portalRooms[0] : layout.portalRoom);
    if (created.value("ok", false)) request.runSerial = runActiveSerial;
    else if (created.value("status", "") == "uncertain" && runError.empty())
        runError = "test portal creation uncertain; inspect the source before continuing";
    return created;
}
json SavedSetPieces() {
    json ids = json::array();
    for (unsigned i = 0; i < runSetPieces.size(); ++i)
        if (runSetPieces[i]) ids.push_back(i);
    return ids;
}
bool RestoreSetPieces(const json& snapshot, RoguelikeLoot::SetDiscoveries& pieces) {
    pieces.reset();
    if (!snapshot.contains("set_pieces")) return true; // Earlier snapshots.
    const auto& ids = snapshot.at("set_pieces");
    if (!ids.is_array() || ids.size() > pieces.size()) return false;
    for (const auto& id : ids) {
        if (!id.is_number_integer() || id < 0 || id >= pieces.size()) return false;
        pieces.set(id.get<unsigned>());
    }
    return true;
}
bool ParseRunSnapshot(const json& snapshot, UnitAny* player,
    RunResumeState& resume, std::string& error) {
    const char* character = player->pPlayerData->szName;
    int version, active;
    if (!snapshot.is_object() ||
        !SnapshotInteger(snapshot, "version", 1, 4, version) ||
        !snapshot.contains("character") ||
        !snapshot["character"].is_string() ||
        snapshot["character"].get<std::string>() != character ||
        !SnapshotInteger(snapshot, "active_level", 1, 254, active) ||
        !snapshot.contains("edges") || !snapshot["edges"].is_array() ||
        !snapshot.contains("root_cleared") ||
        !snapshot["root_cleared"].is_boolean() ||
        (version == 4 && !snapshot.contains("set_pieces")) ||
        !RestoreSetPieces(snapshot, resume.setPieces) ||
        !snapshot.contains("starter_settled") ||
        !snapshot["starter_settled"].is_boolean()) {
        error = "saved route header is malformed or belongs to another character";
        return false;
    }
    // v1–3 stored a one-way route in physical-ID order. Validate the entire
    // chain, including discarded forward edges, but retain only the active visit.
    const bool compact = version == 4;
    const auto& edges = snapshot["edges"];
    const bool rootCleared = snapshot["root_cleared"].get<bool>();
    std::array<const json*, 255> outgoing{};
    std::array<bool, 255> destinationSeen{};
    for (const json& edge : edges) {
        int from, to;
        if (!SnapshotInteger(edge, "from", 1, 254, from) ||
            !SnapshotInteger(edge, "to", 1, 254, to) ||
            (from != 1 && from != 20 && !RoguelikeProgression::IsArenaRow(from)) ||
            (to == 20 ? from != 1 : !RoguelikeProgression::IsArenaRow(to)) ||
            (version == 1 && from == 1 && to != 20) ||
            (compact && (from != 1 || to != active)) ||
            from == to || outgoing[from] || destinationSeen[to]) {
            error = "saved route edges are invalid or branched";
            return false;
        }
        outgoing[from] = &edge;
        destinationSeen[to] = true;
    }
    if (!outgoing[1]) {
        error = "saved route has no authenticated run entrance";
        return false;
    }
    // Legacy paired routes could be saved back in town. Their entrance,
    // rather than any discarded child, is the checkpoint in that case.
    if (active == 1) active = outgoing[1]->at("to").get<int>();
    int from = 1;
    int depth = 0;
    std::optional<RunResumeState> discarded;
    while (const json* edge = outgoing[from]) {
        const int to = edge->at("to").get<int>();
        ++depth;
        auto& visit = to == active ? resume : discarded.emplace();
        if (to == 20) {
            if (!edge->contains("cleared") || !edge->at("cleared").is_boolean() ||
                (compact && edge->at("cleared").get<bool>() != rootCleared)) {
                error = "saved town-to-Tower edge is malformed";
                return false;
            }
            visit.rootCleared = edge->at("cleared").get<bool>();
        } else {
            if (!edge->contains("zone") ||
                !ReadZoneSnapshot(edge->at("zone"), to, compact ? 0 : depth, visit)) {
                error = "saved zone roll is invalid";
                return false;
            }
            const auto& zone = visit.zone;
            if (from == 1 && (visit.rootCleared != rootCleared ||
                ((!compact || zone.absoluteDepth == 1) &&
                    (zone.kind != Pending::ZoneKind::Monster || zone.depth != 1 ||
                     zone.monsterLevel != 1 || zone.testOnly)))) {
                error = "saved dynamic run root is invalid";
                return false;
            }
        }
        from = to;
    }
    if (static_cast<size_t>(depth) != edges.size() || !destinationSeen[active]) {
        error = "saved route is disconnected from its active level";
        return false;
    }
    if (active != 20 && resume.zone.kind == Pending::ZoneKind::Monster && !resume.zone.testOnly)
        ApplyZoneFocus(resume.zone, D2COMMON_GetUnitStat(player, STAT_LEVEL, 0) >= 99);
    std::array<bool, 255> used{};
    used[active] = true;
    if (snapshot.contains("offers")) {
        const auto& offers = snapshot["offers"];
        if (!offers.is_array() || offers.size() > 3 || (!offers.empty() && !resume.rootCleared)) {
            error = "invalid saved portal count";
            return false;
        }
        const int depthNow = active == 20 ? 1 : resume.zone.absoluteDepth;
        const int next = depthNow == INT_MAX ? INT_MAX : depthNow + 1;
        for (const auto& offer : offers) {
            int target;
            RunResumeState parsed;
            if (!SnapshotInteger(offer, "level", 13, 254, target) ||
                !RoguelikeProgression::IsArenaRow(target) || used[target] ||
                !ReadZoneSnapshot(offer, target, 0, parsed) ||
                parsed.rootCleared || parsed.zone.testOnly || parsed.zone.replayCombat ||
                parsed.zone.absoluteDepth != next) {
                error = "invalid saved portal destination or roll";
                return false;
            }
            used[target] = true;
            ApplyZoneFocus(parsed.zone, D2COMMON_GetUnitStat(player, STAT_LEVEL, 0) >= 99);
            resume.offers.push_back(std::move(parsed.zone));
        }
    }
    // Reserve all original destinations first so a replacement can never
    // steal a valid portal from later in the saved offer list.
    std::optional<ServerSpawns::ArenaLayouts> layouts;
    auto relocate = [&](Pending::Zone& zone) {
        // A saved Tiny encounter can move only after all the other saved
        // destinations have been reserved. Preserve the roll, not the old floor.
        if (ImmediateThreeChoices(zone.kind) && !NeedsExtendedSlot(zone.kind) && !zone.legacySummit) {
            if (!layouts) {
                const auto* table = Tables();
                if (!table || !ServerSpawns::ReadArenaLayouts(*table, layouts.emplace())) {
                    error = "cannot verify saved encounter layouts"; return false;
                }
            }
            if (layouts->smallEncounter[zone.level]) return true;
            if (layouts->tinyEncounter[zone.level]) {
                for (int id = 138; id <= 254; ++id) {
                    if (!used[id] && layouts->smallEncounter[id] && IsRunArenaLevel(id)) {
                        zone.level = id;
                        used[id] = true;
                        return true;
                    }
                }
            }
            error = "no compatible Small layout for saved encounter"; return false;
        }
        if (UberArena(zone.level) ? (BossZone(zone.kind) &&
            RoguelikeUber::Destination(zone.level, zone.classId)) :
            IsRunArenaLevel(zone.level) && (zone.level >= 138 || !NeedsExtendedSlot(zone.kind)))
            return true;
        if (!layouts) {
            const auto* table = Tables();
            if (!table || !ServerSpawns::ReadArenaLayouts(*table, layouts.emplace())) {
                error = "cannot verify replacement layouts for saved route";
                return false;
            }
        }
        zone.level = RoguelikeProgression::ReplacementArena(
            zone.level, used, layouts->ids, layouts->summit);
        if (!zone.level) { error = "no free extended slot for saved zone"; return false; }
        used[zone.level] = true;
        return true;
    };
    if (active != 20 && !relocate(resume.zone)) return false;
    for (auto& offer : resume.offers) if (!relocate(offer)) return false;
    resume.rootLevel = active == 20 ? 20 : resume.zone.level;
    resume.starterSettled = snapshot["starter_settled"].get<bool>();
    error.clear();
    return true;
}
bool LoadRunSnapshot(UnitAny* player, std::shared_ptr<RunResumeState>& saved,
    std::string& error) {
    std::string path;
    if (!RunSnapshotPath(player, path)) {
        error = "cannot derive a safe character route-snapshot path";
        return false;
    }
    HANDLE file = CreateFileA(path.c_str(), GENERIC_READ, FILE_SHARE_READ,
        nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        const DWORD code = GetLastError();
        if (code == ERROR_FILE_NOT_FOUND || code == ERROR_PATH_NOT_FOUND) {
            error.clear();
            return true;
        }
        error = "cannot open saved route snapshot";
        return false;
    }
    LARGE_INTEGER length{};
    if (!GetFileSizeEx(file, &length) || length.QuadPart < 2 ||
        length.QuadPart > 512 * 1024) {
        CloseHandle(file);
        error = "saved route snapshot size is invalid";
        return false;
    }
    std::string bytes(static_cast<size_t>(length.QuadPart), '\0');
    DWORD received = 0;
    const bool read = ReadFile(file, bytes.data(),
        static_cast<DWORD>(bytes.size()), &received, nullptr) &&
        received == bytes.size();
    CloseHandle(file);
    if (!read) {
        error = "saved route snapshot read was incomplete";
        return false;
    }
    const json snapshot = json::parse(bytes, nullptr, false);
    // A deleted character's route file can outlive the .d2s. Never attach a
    // progressed checkpoint to a new level-one character with the same name.
    int savedClass;
    if (snapshot.contains("character_class")) {
        if (!SnapshotInteger(snapshot, "character_class", 0, 6, savedClass)) {
            error = "invalid saved character class";
            return false;
        }
        if (static_cast<DWORD>(savedClass) != player->dwTxtFileNo) return true;
    }
    auto parsed = std::make_shared<RunResumeState>();
    if (!ParseRunSnapshot(snapshot, player, *parsed, error)) return false;
    if ((parsed->rootCleared || parsed->zone.absoluteDepth > 1) &&
        D2COMMON_GetUnitStat(player, STAT_LEVEL, 0) == 1 &&
        !D2COMMON_GetUnitStat(player, STAT_EXP, 0)) return true;
    parsed->snapshotPath = std::move(path);
    saved = std::move(parsed);
    return true;
}
bool SaveRunSnapshot(void* game, UnitAny* player, std::string& error) {
    if (runResume.active) return true; // Preserve the prior complete route during reconstruction.
    if (!game || runGame.load(std::memory_order_acquire) != game ||
        player != runPlayer || runEpoch.empty()) return true;
    std::string path;
    if (runCharacterName.empty() ||
        !RunSnapshotPath(runCharacterName, path)) {
        error = "cannot derive a safe character route-snapshot path";
        return false;
    }
    const int to = runStage.load(std::memory_order_acquire);
    if ((to != 20 && (!IsRunArenaLevel(to) || !zoneSlots[to].configured)) ||
        to != runRootLevel || runRouteNext[1] != to || runRouteParent[to] != 1) {
        error = "active run has no selected entrance route to save";
        return false;
    }
    json edge = {{"from", 1}, {"to", to}};
    if (to == 20) {
        edge["cleared"] = runCleared[20];
    } else {
        const ZoneSlot& slot = zoneSlots[to];
        Pending::Zone zone{to, slot.selectedClassId,
            slot.configuredRow.wMonLvl[0], slot.rolledDensity,
            slot.magicFind};
        zone.monsterClasses = slot.selectedMonsterClasses;
        zone.monsterClassCount = slot.selectedMonsterClassCount;
        zone.depth = slot.depth;
        zone.absoluteDepth = slot.absoluteDepth ? slot.absoluteDepth : slot.depth;
        if (zone.absoluteDepth < 1 || zone.depth < 1 || zone.depth > 99 ||
            (!slot.testOnly && zone.depth != (std::min)(99, zone.absoluteDepth))) {
            error = "active checkpoint depth is invalid";
            return false;
        }
        zone.densityBaseline = slot.densityBaseline;
        zone.affixes = slot.affixes;
        zone.kind = slot.kind;
        zone.otherShrine = slot.otherShrine;
        if (slot.kind == Pending::ZoneKind::Merchant) {
            zone.marketAct = slot.townAct;
            zone.merchantRoleOverride = slot.merchantRoleOverride;
            zone.merchantRoleClasses = slot.merchantRoleClasses;
            zone.essenceStocked = slot.essenceOffer.stocked;
            zone.uberSold = slot.uberOffer.sold;
            zone.gheedSold = slot.gheedSold;
        }
        zone.reward = slot.reward;
        zone.bossSuperuniqueId = slot.bossSuperuniqueId;
        zone.bossFormation = slot.bossFormation;
        zone.uberTier = slot.uberTier;
        zone.bossDeathLootPaid = slot.bossDeathLootPaid;
        zone.bossRewardsPaid = slot.bossRewardsPaid;
        zone.lootScaleBP = slot.lootScaleBP;
        zone.replayCombat = !runCleared[to] && (slot.replayCombat || slot.killedHostile);
        zone.secondOtherShrine = slot.secondOtherShrine;
        zone.testOnly = slot.testOnly;
        zone.encounter = slot.encounter;
        zone.legacySummit = slot.legacySummit;
        zone.forgeEffects = slot.forgeEffects;
        zone.forgeCount = slot.forgeCount;
        zone.forgeSelection = slot.forgeSelection;
        zone.forgeTokenDropped = slot.forgeTokenDropped;
        zone.forgeTokenId = slot.forgeTokenId;
        zone.armoryRemaining = slot.armoryRemaining;
        zone.imbueSpent = slot.imbueSpent;
        zone.malusGuardDead = slot.malusGuardDead;
        zone.malusClaimed = slot.malusClaimed;
        zone.fallenCount = slot.fallenCount;
        zone.fallenHalfMask = slot.fallenHalfMask;
        zone.fallenKilledMask = slot.fallenKilledMask;
        zone.urnOpened = slot.urnOpened;
        zone.urnClearedMask = slot.urnClearedMask;
        if (slot.selectedMonsterClassCount > slot.selectedMonsterClasses.size() ||
            (slot.kind == Pending::ZoneKind::Monster &&
                (!slot.selectedMonsterClassCount ||
                 slot.selectedMonsterClasses[0] != slot.selectedClassId)) ||
            (slot.kind != Pending::ZoneKind::Monster &&
                slot.selectedMonsterClassCount)) {
            error = "route monster roster cannot be serialized safely";
            return false;
        }
        if (runChestUniqueCounts[to] > runChestUniqueIds[to].size()) {
            error = "chest unique exclusion history exceeds snapshot capacity";
            return false;
        }
        json zoneData = ZoneSnapshot(zone, runCleared[to],
            runChestSettled[to], runChestUniqueIds[to],
            runChestUniqueCounts[to]);
        if (zoneData["affixes"].is_null()) {
            error = "zone affix roll cannot be serialized";
            return false;
        }
        edge["zone"] = std::move(zoneData);
    }
    json snapshot = {{"version", 4}, {"character", runCharacterName},
        {"active_level", to}, {"root_cleared", runCleared[to]},
        {"starter_settled", runStarterSettled.load(std::memory_order_acquire)},
        {"set_pieces", SavedSetPieces()}, {"edges", json::array()}};
    snapshot["edges"].push_back(std::move(edge));
    snapshot["character_class"] = runCharacterClass;
    // Read the current jobs, not the original roll: paid rerolls can change
    // the target or retire siblings. Never persist game-local object IDs.
    std::array<std::shared_ptr<Pending>, 3> live{};
    {
        std::lock_guard<std::mutex> lock(mutex);
        for (const auto& [id, job] : ownedJobs) {
            if (job->offerIndex >= 0 && job->triggerSource == to &&
                job->runSerial == runActiveSerial && job->expectedEpoch == runEpoch &&
                job->completed && job->zoneJob)
                live[job->offerIndex] = job;
        }
    }
    auto& offers = snapshot["offers"] = json::array();
    for (const auto& job : live) {
        if (job) offers.push_back(ZoneSnapshot(*job->zoneJob, false, {}, {}, 0));
    }
    const std::string bytes = snapshot.dump();
    const std::string temporary = path + ".tmp";
    if (temporary.size() >= MAX_PATH) {
        error = "route snapshot temporary path is too long";
        return false;
    }
    HANDLE file = CreateFileA(temporary.c_str(), GENERIC_WRITE, 0, nullptr,
        CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        error = "cannot create route snapshot";
        return false;
    }
    DWORD written = 0;
    const bool persisted = WriteFile(file, bytes.data(),
        static_cast<DWORD>(bytes.size()), &written, nullptr) &&
        written == bytes.size() && FlushFileBuffers(file);
    CloseHandle(file);
    if (!persisted || !MoveFileExA(temporary.c_str(), path.c_str(),
            MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileA(temporary.c_str());
        error = "atomic route snapshot replacement failed";
        return false;
    }
    error.clear();
    return true;
}
int FindFreshRunRoot(UnitAny* player, std::string& error) {
    TargetStatus tower{};
    const bool towerUnused = TargetUnused(player, 20, &tower);
    const bool towerFresh = towerUnused && !runUsedAreas[20];
    if (!tower.sourceFound || !tower.listVerified) {
        error = "server level list is not verified";
        return 0;
    }
    std::array<bool, 255> fresh{};
    for (int level = 13; level <= 254; ++level) {
        if (level == 17) level = 138;
        fresh[level] = FreshRunArenaAvailable(player, level);
    }
    const int root = RoguelikeProgression::SelectFreshRunRoot(towerFresh, fresh);
    if (!root) error = "no unused run root remains";
    else error.clear();
    return root;
}
bool BuildFreshRunRootZone(int target, unsigned seed,
    Pending::Zone& zone, std::string& error) {
    std::minstd_rand random(seed ? seed : 1);
    RoguelikeProgression::EncounterSelection selection{};
    const std::array<std::uint16_t, 2> noExcluded{};
    int densityBaseline = 0;
    if (!ServerSpawns::SelectVanillaEncounterPool(
            1, random, noExcluded, 0, selection, densityBaseline, error))
        return false;
    zone = {};
    zone.level = target;
    zone.classId = selection.classes[0];
    zone.monsterClassCount = selection.count;
    for (unsigned index = 0; index < selection.count; ++index)
        zone.monsterClasses[index] = selection.classes[index];
    zone.monsterLevel = 1;
    zone.density = RoguelikeAffixes::NativeDensity(densityBaseline, 0);
    zone.depth = zone.absoluteDepth = 1;
    zone.densityBaseline = densityBaseline;
    zone.kind = Pending::ZoneKind::Monster;
    zone.reward = Pending::RewardFocus::Equipment;
    error.clear();
    return true;
}
json StartTownRun(void* game, UnitAny* player, bool automatic = false) {
    if (!PortalArea(player, 1) || runGame.load(std::memory_order_acquire))
        return Failure("start a fresh run in Rogue Encampment");
    autoEntrance.store(AutoEntrance::Handled, std::memory_order_release);
    std::string error;
    if (!CharacterState::RestoreLevelOneLife(game, player, error))
        return Failure("fresh run life restoration failed: " + error);
    ServerMonsters::Request observe;
    observe.operation = ServerMonsters::Operation::Observe;
    const json state = ObservationTelemetry::Capture(game, player, observe);
    if (!state.value("ok", false) || !state.value("coherent", false) ||
        !state.contains("session_epoch") || !state["session_epoch"].is_string() ||
        !ObservationTelemetry::MatchesContext(state["session_epoch"].get<std::string>(), game, player)) {
        // The client can enter town before the server has published its
        // first coherent epoch. No entrance or saved route has been touched.
        if (automatic) autoEntrance.store(AutoEntrance::Waiting, std::memory_order_release);
        return Failure("game epoch unavailable for run entrance");
    }
    const std::string epoch = state["session_epoch"].get<std::string>();
    if (runAreaUsageGame != game || runAreaUsageEpoch != epoch) {
        runAreaUsageGame = game;
        runAreaUsageEpoch = epoch;
        runUsedAreas.fill(false);
    }
    const json portalCleanup = RemoveRunOwnedObjects(game, player);
    if (!portalCleanup.value("ok", false))
        return Failure("previous run portal cleanup uncertain: " + portalCleanup.dump());
    if (!ResetZoneRows(error, game, epoch))
        return Failure("prior run zone restoration failed: " + error);
    error.clear();
    const std::uint64_t entrySerial = ++runEntrySerial;
    const std::string id = "native-entry:" + epoch + ":" +
        std::to_string(entrySerial);
    {
        std::lock_guard<std::mutex> lock(mutex);
        if (ownedJobs.count(id)) return Failure("run entrance was already opened in this game");
    }
    std::shared_ptr<RunResumeState> saved;
    if (!LoadRunSnapshot(player, saved, error))
        return Failure("saved route snapshot unavailable: " + error);
    const int rootLevel = saved ? saved->rootLevel : FindFreshRunRoot(player, error);
    if (!rootLevel)
        return Failure("fresh run destination unavailable: " + error);
    Pending::Zone freshRoot{};
    if (!saved && rootLevel != 20 && !BuildFreshRunRootZone(rootLevel,
            static_cast<unsigned>(entrySerial), freshRoot, error))
        return Failure("fresh run root encounter unavailable: " + error);
    const auto& rootZone = saved ? saved->zone : freshRoot;
    if (rootLevel != 20) {
        Pending configure{};
        configure.expectedEpoch = epoch;
        configure.playerId = player->dwUnitId;
        configure.zoneJob = rootZone;
        const json configured = ConfigureZone(game, player, configure);
        if (!configured.value("ok", false)) {
            error = configured.value("error",
                std::string("configuration failed"));
            std::string restoreError;
            if (!ResetZoneRows(restoreError, game, epoch))
                error += "; zone restoration uncertain: " + restoreError;
            return Failure("run root configuration failed: " + error);
        }
    }
    if (!InstallChoiceNames(error)) return Failure("run labels unavailable: " + error);
    UpgradePortalStacks(player);
    auto entry = std::make_shared<Pending>();
    entry->id = id;
    entry->fingerprint = "native-entry";
    entry->expectedEpoch = epoch;
    entry->playerId = player->dwUnitId;
    entry->triggerJob = rootLevel;
    entry->triggerSource = 1;
    entry->townEntry = true;
    entry->runSerial = entrySerial;
    entry->resumeRun = saved != nullptr;
    entry->zoneJob = rootLevel == 20 ?
        Pending::Zone{20, 5, 1, 2400, 0, 1} : rootZone;
    entry->resumeSnapshot = std::move(saved);
    if (!ReservePortalNonce(id, entry->fingerprint,
            {{"ok", false}, {"status", "unconfirmed"}, {"request_id", id}}))
        return Failure("run entrance receipt capacity reached");
    RememberOwned(entry);
    json result = CreateTrigger(game, player, *entry);
    result["resume_available"] = entry->resumeRun;
    result["previous_portal_cleanup"] = portalCleanup;
    result["run_serial"] = entrySerial;
    result["root_level"] = rootLevel;
    if (entry->resumeRun) result["resume_active_level"] = rootLevel;
    {
        std::lock_guard<std::mutex> lock(mutex);
        portalReceipts.at(id).second = result;
        entry->completed = true;
    }
    return result;
}
json BeginRunResume(void* game, UnitAny* player, const Pending& entry,
    DWORD townEntryId, UnitAny* townEntry) {
    if (!entry.resumeSnapshot || !player ||
        runGame.load(std::memory_order_acquire) != game ||
        runPlayer != player || !PortalArea(player, 1))
        return Failure("saved route resume context changed");
    const int rootLevel = entry.resumeSnapshot->rootLevel;
    std::string snapshotPath;
    if (!RunSnapshotPath(player, snapshotPath) || snapshotPath != entry.resumeSnapshot->snapshotPath ||
        rootLevel != entry.triggerJob.value_or(20) ||
        (rootLevel != 20 && !zoneSlots[rootLevel].configured)) {
        CancelTownArm();
        return Failure("saved run root was not prepared by the town entrance");
    }
    const char* cleanupReason = nullptr;
    if (!RetireSelectedTownEntry(game, player, townEntryId, townEntry,
            &cleanupReason)) {
        CancelTownArm();
        json failure = Failure("selected town entry could not be retired");
        failure["cleanup_reason"] = cleanupReason ? cleanupReason :
            "object_removal_failed";
        return failure;
    }
    runStage.store(1, std::memory_order_release);
    runResume = std::move(*entry.resumeSnapshot);
    runResume.active = true;
    runSetPieces = runResume.setPieces;
    runRootLevel = rootLevel;
    runCleared[rootLevel] = runResume.rootCleared;
    runStarterSettled.store(rootLevel == 20 ? runResume.rootCleared : runResume.starterSettled,
        std::memory_order_release);
    const bool settled = rootLevel == 20 ? runResume.rootCleared : runResume.zone.resumeCleared;
    runPopulationReady[rootLevel] = settled;
    runWholePopulationReady[rootLevel].store(settled, std::memory_order_release);
    runEncounters[rootLevel] = settled ? 2 : 0;
    runChestSettled[rootLevel] = runResume.chestSettled;
    runChestUniqueIds[rootLevel] = runResume.chestUniqueIds;
    runChestUniqueCounts[rootLevel] = runResume.chestUniqueCount;
    runArrivalLevel = rootLevel;
    const json warp = WarpToFreshLevel(game, player, rootLevel);
    const bool accepted = warp.value("ok", false) ||
        PortalArea(player, rootLevel);
    runArrivalLevel = 0;
    if (!accepted) {
        runResume = {};
        CancelTownArm();
        return {{"ok", false}, {"status", "transition_rejected"},
            {"destination_level", rootLevel}, {"warp", warp}};
    }
    runUsedAreas[rootLevel] = true;
    runRouteNext[1] = rootLevel;
    runRouteParent[rootLevel] = 1;
    runBossKillWitness.store(false, std::memory_order_release);
    runClearRetry.store(!settled && zoneSlots[rootLevel].kind == Pending::ZoneKind::Monster,
        std::memory_order_release);
    runBossDamageCount = 0;
    runDamageNativeLevel = 0;
    runBossProjectileHits = 0;
    runBossProjectileOriginal = runBossProjectileApplied = 0;
    runStage.store(rootLevel, std::memory_order_release);
    AbyssTelemetry::recorder.Update([&](auto& r) {
        if (!entry.zoneJob) return;
        auto portal = AbyssTelemetry::Describe(*entry.zoneJob, -1);
        r.Stage(AbyssTelemetry::Resume, runCharacterClass, portal);
    });
    abyssEntryVoice.store(kAbyssVoicePending, std::memory_order_release);
    ContinueRunResume(game, player);
    return {{"ok", true}, {"status", "resume_transition_requested"},
        {"destination_level", rootLevel}, {"root_level", rootLevel},
        {"warp", warp}};
}
void PollRunPopulation(void* game, UnitAny* player, int level);
void ContinueRunResume(void* game, UnitAny* player) {
    // Population and settlement callbacks may reenter while actors are built.
    std::unique_lock<std::mutex> resumeLock(runResumeContinuationMutex, std::try_to_lock);
    if (!resumeLock.owns_lock() || !runResume.active || runPlayer != player ||
        runGame.load(std::memory_order_acquire) != game || !runError.empty()) return;
    const int level = runResume.rootLevel;
    if (runStage.load(std::memory_order_acquire) != level || !PortalArea(player, level)) return;
    AbyssTelemetry::Arrive(level);
    if (!runPopulationReady[level]) PollRunPopulation(game, player, level);
    if (!runPopulationReady[level] || !runError.empty()) return;
    const bool reopen = level == 20 ? runResume.rootCleared : runResume.zone.resumeCleared;
    if (!runEncounters[level] || reopen) {
        if (level == 20) CompleteStarterEncounter(game, player);
        else CompleteArenaEncounter(game, player, level);
    }
    if (!runEncounters[level] || runEncounters[level] == kEncounterBuilding || !runError.empty()) return;
    // Noncombat exits were recreated with their event. Only an already-paid
    // combat clear needs its saved choices without running the clear award again.
    if (reopen) ServerSpawns::OfferChoices(game, level);
    if (runChoicePlacementPending.load(std::memory_order_acquire)) {
        if (!reopen) ServerSpawns::OfferChoices(game, level);
        if (runChoicePlacementPending.load(std::memory_order_acquire)) return;
    }
    if (!runError.empty()) return;
    if (!DeleteFileA(runResume.snapshotPath.c_str()) && GetLastError() != ERROR_FILE_NOT_FOUND) {
        runError = "rebuilt route but could not remove the consumed snapshot";
        OutputDebugStringA("Roguelike resume snapshot cleanup failed\n");
    }
    runResume = {};
}
void ReportStart(void* game, UnitAny* player, const json& result) {
    std::string text = !result.value("ok", false) ?
        "Run start failed: " + result.value("error", std::string("entrance unavailable")) :
        result.value("resume_available", false) ?
        "Saved run ready. Click the Return to the Abyss portal." :
        "Roguelike entrance opened. Click the Enter the Abyss portal.";
    if (text.size() > 120) text.resize(120);
    BYTE message[128] = {0x15, 1, 0};
    memcpy(message + 3, text.data(), text.size());
    originalChat(game, player, message, static_cast<int>(text.size() + 4));
}
json DropSanctuaryItem(void* game, UnitAny* player,
    int baseId, int playerLevel, DWORD seed) {
    Pending reward;
    reward.id = "sanctuary-reward";
    reward.playerId = player->dwUnitId;
    reward.level = playerLevel;
    reward.quality = 2;
    reward.seed = seed ? seed : 1;
    reward.expectedEpoch = runEpoch;
    reward.baseId = baseId;
    const GroundItemResult generated = CreateGroundItem(
        game, player, reward, nullptr, false, 0, false);
    if (generated.error) {
        json failure = Failure(generated.error);
        if (generated.item)
            failure["cleanup_uncertain"] = !RemoveRolledItem(game, player, generated.item);
        return failure;
    }
    return {{"ok", true}, {"item_id", generated.item->dwUnitId}};
}
int SanctuaryPotionBase(bool full) {
    D2ItemDataTbl* bases = nullptr;
    sgptDataTable* records = nullptr;
    if (!RewardTables(bases, records)) return -1;
    for (int baseId = 0; baseId < bases->nItemsTxtRecordCount; ++baseId) {
        const ItemsTxt& row = bases->pItemsTxt[baseId];
        if (row.szCode[0] == 'r' && row.szCode[1] == 'v' &&
            row.szCode[2] == (full ? 'l' : 's') &&
            (row.szCode[3] == '\0' || row.szCode[3] == ' ') &&
            !row.bquest && RewardBaseIsPotion(bases, records, baseId))
            return baseId;
    }
    return -1;
}
void DropSanctuaryChestRewards(void* game, UnitAny* player, int level, DWORD id) {
    const int playerLevel = MarketCharacterLevel();
    if (playerLevel < 1 || playerLevel > 99) {
        ReportRunDropFailure(game, player, Failure("sanctuary chest has no valid character level"));
        return;
    }
    std::minstd_rand random(GetTickCount() ^ id ^ (level * 2654435761u));
    const int regularBase = SanctuaryPotionBase(false);
    const int fullBase = SanctuaryPotionBase(true);
    if (regularBase < 0 || fullBase < 0) {
        ReportRunDropFailure(game, player, Failure("compiled rejuvenation potion bases unavailable"));
        return;
    }
    random.discard(1); // Mix nearby tick counts before sampling the count.
    const unsigned count = RoguelikeLoot::DepthReward(std::uniform_int_distribution<unsigned>(
        4, RoguelikeLoot::kSanctuaryMaximumRejuvenations)(random),
        zoneSlots[level].absoluteDepth, RoguelikeLoot::kSanctuaryMaximumRejuvenations);
    for (unsigned i = 0; i < count; ++i) {
        const int base = RoguelikeLoot::SanctuaryFullRejuvenation(
            playerLevel, static_cast<DWORD>(random())) ? fullBase : regularBase;
        const json reward = DropSanctuaryItem(game, player, base,
            playerLevel, static_cast<DWORD>(random()));
        if (!reward.value("ok", false)) {
            ReportRunDropFailure(game, player, reward);
            if (!runError.empty()) return;
            continue;
        }
        runChestRewardIds[level][0][runChestRewardCounts[level][0]++] =
            reward["item_id"].get<DWORD>();
    }
}
void SettleSanctuaryChest(void* game, UnitAny* player, int level) {
    if (!runCleared[level] || !runError.empty() ||
        !ObservationTelemetry::MatchesContext(runEpoch, game, player) ||
        runChestSettled[level][0]) return;
    const DWORD id = runChestIds[level][0];
    if (!id) return;
    UnitAny* chest = FindServerObject(game, id, 397);
    if (!chest || chest->dwTxtFileNo != 397 ||
        !Readable(chest->pObjectData, sizeof(ObjectData)) ||
        (chest->dwMode != OBJ_MODE_IDLE && chest->dwMode != OBJ_MODE_OPERATING &&
         chest->dwMode != OBJ_MODE_OPENED)) {
        runChestSettled[level][0] = true;
        ++runDropFailureCount;
        runDropError = "owned sanctuary chest identity or state changed";
        return;
    }
    if (chest->dwMode != OBJ_MODE_OPENED) {
        if (chest->dwMode == OBJ_MODE_IDLE) chest->pObjectData->ChestLocked = 0;
        return;
    }
    runChestSettled[level][0] = true; // Never replay an uncertain reward.
    DropSanctuaryChestRewards(game, player, level, id);
}
json DropRerollConsumable(void* game, UnitAny* player, int playerLevel,
    DWORD seed, const char* code) {
    D2ItemDataTbl* bases = nullptr;
    sgptDataTable* records = nullptr;
    if (!RewardTables(bases, records))
        return Failure("compiled reroll consumable rows unavailable");
    DWORD itemCode = 0;
    memcpy(&itemCode, code, sizeof(itemCode));
    int baseId = -1;
    const ItemsTxt* base = D2COMMON_GetItemTextFromItemCode(itemCode, &baseId);
    if (!base || baseId < 0 || baseId >= bases->nItemsTxtRecordCount ||
        base != bases->pItemsTxt + baseId || base->dwcode != itemCode)
        return Failure("reroll consumable base unavailable");
    return DropSanctuaryItem(game, player, baseId, playerLevel, seed);
}
json DropTreasureScroll(void* game, UnitAny* player, int playerLevel,
    DWORD seed, std::minstd_rand& random, RoguelikeLoot::ChestReroll kind) {
    constexpr const char* edicts[] = {
        "qbs ", "qmt ", "qsh ", "qch ", "qeq ",
        "qso ", "qun ", "qse ", "qjw ", "qcm "
    };
    const char* code = kind == RoguelikeLoot::ChestReroll::Talisman ? "rrl " :
        edicts[std::uniform_int_distribution<unsigned>(0, std::size(edicts) - 1)(random)];
    return DropRerollConsumable(game, player, playerLevel, seed, code);
}
json DropTreasureItem(void* game, UnitAny* player, int itemLevel,
    int playerLevel, DWORD seed, RoguelikeLoot::ChestReward kind,
    const int* excludedIds, unsigned excludedCount) {
    const int quality = kind == RoguelikeLoot::ChestReward::Unique ? 7 :
        kind == RoguelikeLoot::ChestReward::Set ? 5 :
        kind == RoguelikeLoot::ChestReward::Magic ? 4 : 6;
    const auto spawn = [&](int requestedQuality) {
        return DropRunReward(game, player, itemLevel, playerLevel,
            requestedQuality, false, seed, 0, nullptr,
            RoguelikeLoot::BaseKind::Equipment, 0, false,
            excludedIds, excludedCount);
    };
    json reward = spawn(quality);
    // Low-depth tables may not contain a named item; keep the slot as a rare.
    if ((quality == 7 || quality == 5) &&
        !reward.value("ok", false) &&
        reward.value("error", "") ==
            "no compiled level-eligible reward base and quality")
        reward = spawn(6);
    return reward;
}
json DropShardStack(void* game, UnitAny* player, UnitAny* dropper,
    int itemLevel, DWORD seed, int quantity) {
    return DropRunStack(game, player, dropper, itemLevel, seed, "wss ", quantity);
}
void RecordChestBonus(void* game, UnitAny* player, int level, unsigned index,
    const json& reward) {
    if (!reward.value("ok", false) || reward.value("omitted", false)) {
        ReportRunDropFailure(game, player, reward.value("omitted", false) ?
            Failure("treasure bonus was unexpectedly omitted") : reward);
        return;
    }
    runChestRewardIds[level][index][runChestRewardCounts[level][index]++] =
        reward["item_id"].get<DWORD>();
}
void DropTreasureGold(void* game, UnitAny* player, int level, unsigned chestIndex,
    int itemLevel, DWORD seed) {
    std::minstd_rand random(seed);
    random.discard(1); // Mix nearby chest seeds before sampling.
    const int count = std::uniform_int_distribution<int>(
        1, RoguelikeLoot::kChestMaximumGoldPiles)(random);
    const int minimum = RoguelikeLoot::ChestGoldRollMinimum(zoneSlots[level].depth);
    std::uniform_int_distribution<int> amount(minimum, minimum + minimum / 2);
    for (int i = 0; i < count; ++i) {
        const int gold = RoguelikeLoot::DroppedGold(amount(random));
        RecordChestBonus(game, player, level, chestIndex,
            DropRunMisc(game, player, nullptr, itemLevel, static_cast<DWORD>(random()),
                "gld ", nullptr, nullptr, 2, false, gold));
        if (!runError.empty()) return;
    }
}
void SettleChestRewards(void* game, UnitAny* player, int level) {
    if (zoneSlots[level].kind != Pending::ZoneKind::Chest ||
        !runCleared[level] || !runError.empty() ||
        !ObservationTelemetry::MatchesContext(runEpoch, game, player))
        return;
    for (unsigned index = 0; index < runChestIds[level].size(); ++index) {
        const DWORD id = runChestIds[level][index];
        if (!id || runChestSettled[level][index]) continue;
        UnitAny* chest = FindServerObject(game, id, 397);
        if (!chest || chest->dwTxtFileNo != 397 ||
            !Readable(chest->pObjectData, sizeof(ObjectData)) ||
            (chest->dwMode != OBJ_MODE_IDLE &&
             chest->dwMode != OBJ_MODE_OPERATING &&
             chest->dwMode != OBJ_MODE_OPENED)) {
            runChestSettled[level][index] = true; // Never operate an unauthenticated chest.
            ++runDropFailureCount;
            runDropError = "owned treasure chest identity or state changed";
            continue;
        }
        if (chest->dwMode != OBJ_MODE_OPENED) {
            if (chest->dwMode == OBJ_MODE_IDLE) chest->pObjectData->ChestLocked = 0;
            continue;
        }
        // The first persisted claim consumes the room's shard stack, even on resume.
        auto& claims = runChestSettled[level];
        const bool firstClaim = std::find(claims.begin(), claims.end(), true) == claims.end();
        claims[index] = true; // Never replay an uncertain drop.
        RollUberSource(game, player, nullptr, zoneSlots[level], RoguelikeUberSources::Chest);
        if (!runError.empty()) return;
        const DWORD entropy = GetTickCount() ^ id ^ (level * 2654435761u);
        const int itemLevel = RoguelikeLoot::RewardItemLevel(
            zoneSlots[level].configuredRow.wMonLvl[0],
            zoneSlots[level].depth, zoneSlots[level].testOnly);
        const int playerLevel = MarketCharacterLevel();
        if (playerLevel < 1 || playerLevel > 99) {
            ++runDropFailureCount;
            runDropError = "treasure chest has no valid character level";
            continue;
        }
        std::minstd_rand random(entropy);
        random.discard(1);
        const unsigned rewardCount = std::uniform_int_distribution<unsigned>(
            1, RoguelikeLoot::kChestMaximumRewards)(random);
        unsigned& uniqueCount = runChestUniqueCounts[level];
        auto& uniqueIds = runChestUniqueIds[level];
        if (uniqueCount > uniqueIds.size() - rewardCount) {
            ++runDropFailureCount;
            runDropError = "chest unique exclusion history is full";
            continue;
        }
        if (firstClaim) {
            const DWORD shardSeed = entropy ^ 0xe6546b64u;
            std::minstd_rand shardRandom(shardSeed);
            shardRandom.discard(1);
            const int shardCount = RoguelikeLoot::DepthReward(
                std::uniform_int_distribution<int>(1, 2)(shardRandom), zoneSlots[level].absoluteDepth, 3);
            RecordChestBonus(game, player, level, index,
                DropShardStack(game, player, nullptr, itemLevel, shardSeed, shardCount));
            if (!runError.empty()) return;
            if (RollChaseMaterial(shardRandom, RoguelikeLoot::kVialOneIn, zoneSlots[level].absoluteDepth)) {
                RecordChestBonus(game, player, level, index,
                    DropRunMisc(game, player, nullptr, 131, shardRandom(), "lsvl"));
                if (!runError.empty()) return;
            }
        }
        for (unsigned rewardIndex = 0; rewardIndex < rewardCount; ++rewardIndex) {
            const DWORD rewardSeed = entropy ^
                (0x9e3779b9u * (rewardIndex + 1));
            const auto kind = RoguelikeLoot::ChestRewardForRoll(
                static_cast<unsigned>(random()), zoneSlots[level].absoluteDepth);
            const json reward = DropTreasureItem(game, player, itemLevel,
                playerLevel, rewardSeed, kind, uniqueIds.data(), uniqueCount);
            if (!reward.value("ok", false) || reward.value("omitted", false)) {
                ReportRunDropFailure(game, player, reward.value("omitted", false) ?
                    Failure("treasure reward was unexpectedly omitted") : reward);
                if (!runError.empty()) return;
                continue;
            }
            if (kind == RoguelikeLoot::ChestReward::Unique &&
                reward.contains("unique_id")) {
                const int uniqueId = reward["unique_id"].get<int>();
                if (!RoguelikeLoot::WssUniqueIdExcluded(
                        uniqueId, uniqueIds.data(), uniqueCount))
                    uniqueIds[uniqueCount++] = uniqueId;
            }
            runChestRewardIds[level][index][runChestRewardCounts[level][index]++] =
                reward["item_id"].get<DWORD>();
        }
        const auto reroll = RoguelikeLoot::ChestRerollForRoll(
            static_cast<unsigned>(random()), zoneSlots[level].absoluteDepth);
        if (reroll != RoguelikeLoot::ChestReroll::None)
            RecordChestBonus(game, player, level, index,
                DropTreasureScroll(game, player, playerLevel,
                    static_cast<DWORD>(random()), random, reroll));
        if (!runError.empty()) return;
        DropTreasureGold(game, player, level, index, itemLevel, entropy ^ 0xfd7046c5u);
        if (!runError.empty()) return;
    }
}
void PollRunPopulation(void* game, UnitAny* player, int level) {
    ServerMonsters::Request request;
    request.operation = ServerMonsters::Operation::Area;
    const json census = ServerMonsters::Execute(game, player, request);
    if (ArrivalCensusReady(level, census)) ServerSpawns::OnPopulationCompleted(level);
}
void SettleRunAfterArrival(void* game, UnitAny* player) {
    const int level = runStage.load(std::memory_order_acquire);
    if (runGame.load(std::memory_order_acquire) != game ||
        runPlayer != player || !PortalArea(player, level)) return;
    ServerMonsters::FlushLateMonsters(game);
    if (!runResume.active && runChoicePlacementPending.load(std::memory_order_acquire) &&
        ObservationTelemetry::MatchesContext(runEpoch, game, player))
        ServerSpawns::OfferChoices(game, level);
    if (level == 20 && runClearRetry.load(std::memory_order_acquire) &&
        ObservationTelemetry::MatchesContext(runEpoch, game, player))
        ServerSpawns::TryCompleteClear(game, level);
    if (level != 20) {
        if (level >= 13 && level <= 254 && zoneGame == game && runError.empty() &&
            zoneSlots[level].configured &&
            ObservationTelemetry::MatchesContext(runEpoch, game, player)) {
            if (!runPopulationReady[level]) {
                if (zoneSlots[level].kind == Pending::ZoneKind::Monster &&
                    !runWholePopulationReady[level].load(std::memory_order_acquire))
                    ServerSpawns::OnWorldPopulationCompleted();
                else PollRunPopulation(game, player, level);
            }
            if (BossZone(zoneSlots[level].kind) && runError.empty() &&
                runEncounters[level] == 2 && !runCleared[level]) {
                RecoverBossDeaths(game, level);
            }
            if (zoneSlots[level].kind == Pending::ZoneKind::TreasureFallen && runEncounters[level] == 2) {
                TickTreasureFallen(game, player, level);
                const auto& zone = zoneSlots[level];
                if ((zone.fallenHalfMask | zone.fallenKilledMask) == (1u << zone.fallenCount) - 1)
                    fallenPulseLevel.store(0, std::memory_order_release);
            }
        }
        if (level >= 13 && level <= 254 && zoneSlots[level].configured &&
            zoneSlots[level].kind == Pending::ZoneKind::Chest)
            SettleChestRewards(game, player, level);
        if (level >= 13 && level <= 254 && zoneSlots[level].configured &&
            zoneSlots[level].kind == Pending::ZoneKind::Shrine)
            SettleSanctuaryChest(game, player, level);
        if (level >= 13 && level <= 254 &&
            (runBossKillWitness.load(std::memory_order_acquire) ||
             runClearRetry.load(std::memory_order_acquire)) &&
            !runCleared[level] && zoneSlots[level].configured &&
            ObservationTelemetry::MatchesContext(runEpoch, game, player))
            ServerSpawns::TryCompleteClear(game, level);
        if (runResume.active) ContinueRunResume(game, player);
        return;
    }
    if (!runEncounters[20] && !runCleared[20]) {
        ServerMonsters::Request request;
        request.operation = ServerMonsters::Operation::Area;
        json census = ServerMonsters::Execute(game, player, request);
        if (!census.value("ok", false) || census.value("level_id", 0) != 20 ||
            !census.value("room_catalog_complete", false) ||
            !census.value("population_complete", false) ||
            census.value("inactive_hostile_alive_count", -1) != 0) return;
        runPopulationReady[20] = true;
        CompleteStarterEncounter(game, player);
    }
    if (runEncounters[20] || runCleared[20])
        runStarterSettled.store(true, std::memory_order_release);
    if (runResume.active) ContinueRunResume(game, player);
}
// S14 Skills.txt aurastate IDs. Only expiring lists count: passive and
// equipment-granted auras have no player-facing countdown.
struct TimedBuff { DWORD state; const wchar_t* label; };
constexpr TimedBuff timedBuffs[] = {
    {26,L"SH"}, {32,L"BO"}, {51,L"BC"}, {94,L"FR"}, {95,L"BZ"},
    {15,L"CO"}, {10,L"FA"}, {88,L"SA"}, {20,L"CA"}, {13,L"BL"},
    {16,L"EN"}, {188,L"CE"}, {38,L"TS"}, {30,L"ES"}, {14,L"BA"},
    {101,L"HS"}, {233,L"SW"}, {197,L"JO"}, {139,L"WF"}, {140,L"BR"},
    {120,L"FR"}, {117,L"ML"}, {151,L"CY"}, {200,L"HU"}, {145,L"AR"},
    {144,L"HR"}, {157,L"BS"}, {159,L"FD"}, {31,L"VN"}, {158,L"BSH"},
    {153,L"CS"}, {122,L"TS"}, {123,L"CB"}, {124,L"PH"}, {125,L"FF"},
    {126,L"BI"}, {127,L"CT"}, {238,L"MB"}, {215,L"DC"}, {224,L"AT"}
};
struct BuffSnapshot {
    DWORD playerId = 0;
    std::array<unsigned, _countof(timedBuffs)> seconds{};
};
// Only copy coordinates across threads. The renderer never follows a server unit.
struct MonsterDots {
    std::mutex mutex;
    std::array<POINT, 1024> points;
    unsigned count = 0;
    int level = 0;
    ULONGLONG sampled = 0;
};
MonsterDots monsterDots;
const std::string& MapSettingsPath() {
    static const std::string path = [] {
        std::string directory;
        return GameDirectory(directory) ? directory + "Abyss.ini" : std::string{};
    }();
    return path;
}
std::atomic<bool>& MonsterDotsEnabled() {
    static std::atomic<bool> enabled{MapSettingsPath().empty() ||
        GetPrivateProfileIntA("Automap", "MonsterDots", 1, MapSettingsPath().c_str()) != 0};
    return enabled;
}
void __fastcall ChangeMonsterVisibility(MapRow* row) {
    const bool enabled = row->value != 0;
    MonsterDotsEnabled().store(enabled);
    if (MapSettingsPath().empty() || !WritePrivateProfileStringA(
            "Automap", "MonsterDots", enabled ? "1" : "0", MapSettingsPath().c_str()))
        D2CLIENT_PrintGameString(L"Could not save automap setting", Grey);
}
void CaptureMonsterDots(void* game, UnitAny* player) {
    const int level = runStage.load();
    if (level < 13 || level > 254 || !game || game != runGame.load() ||
        player != runPlayer || !player || !MonsterDotsEnabled().load()) return;
    std::lock_guard<std::mutex> guard(monsterDots.mutex);
    monsterDots.count = 0;
    unsigned count = 0;
    if (ServerMonsters::QueryRoomClear(game, player, level, &count,
            monsterDots.points.data(), static_cast<unsigned>(monsterDots.points.size())) ==
            ServerMonsters::RoomClearState::Unavailable) return;
    monsterDots.count = (std::min)(count, static_cast<unsigned>(monsterDots.points.size()));
    monsterDots.level = level;
    monsterDots.sampled = GetTickCount64();
}
std::mutex buffMutex;
BuffSnapshot buffSnapshot;
std::atomic<bool> showBuffTimers{false};
void CaptureBuffTimers(void* game, UnitAny* player) {
    if (!showBuffTimers.load() || !game || game != runGame.load() ||
        !player || player != runPlayer) return;
    const DWORD frame = *reinterpret_cast<const DWORD*>(static_cast<const BYTE*>(game) + 0xA8);
    BuffSnapshot next{};
    next.playerId = player->dwUnitId;
    for (size_t i = 0; i < _countof(timedBuffs); ++i) {
        const DWORD id = timedBuffs[i].state;
        if (!D2COMMON_GetUnitState(player, id)) continue;
        const StatList* list = D2COMMON_GetStateStatList(player, id);
        // D2StatList: state +14, absolute server expiry +18 (25 frames/s).
        if (!list || list->_2[0] != id || !list->_2[1]) continue;
        const LONG frames = static_cast<LONG>(list->_2[1] - frame);
        if (frames > 0) next.seconds[i] = (static_cast<unsigned>(frames) + 24) / 25;
    }
    std::lock_guard<std::mutex> guard(buffMutex);
    buffSnapshot = next;
}
int __fastcall ChatHook(void* game, UnitAny* player, BYTE* packet, int size) {
    const std::string_view command = ChatMessageText(packet, size);
    if (command == "run map") {
        CaptureMonsterDots(game, player);
        return 0;
    }
    if (command == "run timers") {
        CaptureBuffTimers(game, player);
        return 0;
    }
    constexpr std::string_view imbuePrefix = "run imbue ";
    if (command.substr(0, imbuePrefix.size()) == imbuePrefix) {
        SubmitImbueAltar(game, player, command.substr(imbuePrefix.size()));
        return 0;
    }
    if (command == "run aura") {
        PulseRunAura(game, player);
        return 0;
    }
    if (command == "run settle") {
        SettleRunAfterArrival(game, player);
        return 0;
    }
    if (command == "run depth") {
        std::string error;
        if (!RefreshDepthMagic(game, player, error) && !error.empty()) {
            runError = "native depth modifier: " + error;
            OutputDebugStringA(("Roguelike " + runError + "\n").c_str());
        }
        return 0;
    }
    if (command == kAutoEntranceCommand) {
        auto expected = AutoEntrance::Queued;
        if (autoEntrance.compare_exchange_strong(expected, AutoEntrance::Handled)) {
            const auto result = StartTownRun(game, player, true);
            if (autoEntrance.load(std::memory_order_acquire) == AutoEntrance::Handled)
                ReportStart(game, player, result);
        }
        return 0;
    }
    if (command == "run start") {
        ReportStart(game, player, StartTownRun(game, player));
        return 0;
    }
    // Consume only owned nonce RPCs; forward all other chat.
    constexpr size_t textSize = 5 + 32; // .lab:<32 hex characters>
    if (packet && size == static_cast<int>(textSize + 6) && packet[0] == 0x15 &&
        packet[1] == 1 && packet[2] == 0 && !memcmp(packet + 3, ".lab:", 5) &&
        packet[3 + textSize] == 0 && packet[4 + textSize] == 0 && packet[5 + textSize] == 0) {
        std::shared_ptr<Pending> pending;
        {
            std::lock_guard<std::mutex> lock(mutex);
            for (const auto& value : requests) {
                if (!value->completed && !value->running && value->id.size() == 32 &&
                    !memcmp(packet + 8, value->id.data(), 32) &&
                    (player && player->dwUnitId == value->playerId ||
                     !value->expectedEpoch.empty() && !value->portalJob &&
                     !value->triggerJob && !value->zoneJob && !value->levelInventory &&
                     !value->monsterJob && !value->traceJob)) {
                    pending = value; value->running = true; break;
                }
            }
        }
        if (pending) {
            json result;
            if (pending->runStart) {
                result = StartTownRun(game, player);
                result["entry_request_id"] = result.value("request_id", std::string());
                result["request_id"] = pending->id;
            } else if (pending->runArm) {
                result = ArmRun(game, player, *pending);
            } else if (pending->retireJob) {
                result = RetireOwnedPortals(game, player, *pending);
            } else if (pending->triggerJob) {
                result = CreateTestPortal(game, player, *pending);
            } else if (pending->portalJob) {
                result = CreatePortal(game, player, *pending);
            } else if (pending->zoneJob) {
                result = ConfigureZone(game, player, *pending);
            } else if (pending->levelInventory) {
                result = InspectLevels(game, player, *pending);
            } else if (pending->traceJob) {
                result = CombatTelemetry::Start(game, player, *pending->traceJob);
                result["request_id"] = pending->id;
            } else if (pending->monsterJob) {
                result = pending->monsterJob->operation == ServerMonsters::Operation::Observe ?
                    ObservationTelemetry::Capture(game, player, *pending->monsterJob) :
                    ServerMonsters::Execute(game, player, *pending->monsterJob);
                result["request_id"] = pending->id;
            } else result = Generate(game, player, *pending);
            {
                std::lock_guard<std::mutex> lock(mutex);
                if (pending->portalJob || pending->triggerJob || pending->zoneJob || pending->retireJob) {
                    auto stored = portalReceipts.find(pending->id);
                    if (stored != portalReceipts.end() &&
                        stored->second.first == pending->fingerprint)
                        stored->second.second = std::move(result);
                    else pending->result = Failure("mutation nonce receipt missing");
                } else pending->result = std::move(result);
                pending->completed = true;
            }
            completedRequest.notify_all();
            return 0;
        }
    }
    return originalChat(game, player, packet, size);
}
bool Install(std::string& error) {
    HMODULE server = GetModuleHandleA("D2GAME.dll");
    if (!server) { error = "offline server is not loaded"; return false; }
    auto* table = reinterpret_cast<Entry*>(reinterpret_cast<BYTE*>(server) + kPacketTableRva);
    if (!Readable(table + 0x15, sizeof(Entry))) { error = "server callback table unavailable"; return false; }
    Entry* entry = table + 0x15;
    if (entry->callback == ChatHook) return true;
    if (!LabProfile::VerifyServer(error)) return false;
    if (!SetSelectorReady()) { error = "unrecognized S13 set selector"; return false; }
    const BYTE lookupSignature[] = {0x85,0xc9,0x75,0x1f,0x68};
    const BYTE consumeSignature[] = {0x51,0x53,0x56,0x57,0x8b,0xf9};
    const BYTE removeSignature[] = {0x51,0x53,0x57,0x8b,0x7c,0x24,0x10};
    const auto matches = [server](DWORD offset, const BYTE* expected, size_t size) {
        const BYTE* address = reinterpret_cast<const BYTE*>(server) + offset;
        return Readable(address, size) && !memcmp(address, expected, size);
    };
    if (!matches(0xE03A0, lookupSignature, sizeof(lookupSignature)) ||
        !matches(0xD39B0, consumeSignature, sizeof(consumeSignature)) ||
        !matches(0xD2D90, removeSignature, sizeof(removeSignature))) {
        error = "unrecognized S13 item lookup or consumption bindings"; return false;
    }
    auto* constructor = reinterpret_cast<BYTE*>(server) + kCreateRva;
    const BYTE prefix[] = {0x55,0x8B,0x6C,0x24,0x0C,0x57,0x8B,0x7C,0x24,0x0C,0x8B,0x47,0x70};
    auto* addGroundItem = reinterpret_cast<BYTE*>(server) + 0xE0F40;
    static const BYTE addPrefix[] = {
        0x53,0x55,0x8B,0x6C,0x24,0x0C,0x56,0x8B,0xF0,0x8B,0x44,0x24,0x14,0x85,0xC0,0x57};
    static const BYTE addCaller[] = {
        0x8B,0x44,0x24,0x1C,0x8B,0x4C,0x24,0x20,0x6A,0x01,0x53,0x50,
        0x8B,0x44,0x24,0x34,0x8B,0xD5,0xE8,0x42,0xEF,0xFF,0xFF};
    auto* addCallerSite = reinterpret_cast<BYTE*>(server) + 0xE1FE7;
    bool addMatches = Readable(addGroundItem, sizeof(addPrefix)) &&
        !memcmp(addGroundItem, addPrefix, sizeof(addPrefix)) &&
        Readable(addCallerSite, sizeof(addCaller)) &&
        !memcmp(addCallerSite, addCaller, sizeof(addCaller));
    bool codeMatches = Readable(constructor, sizeof(prefix)) && !memcmp(constructor, prefix, sizeof(prefix));
    if (!codeMatches && constructor[0] == 0xE9) {
        const BYTE* detour = constructor + 5 + *reinterpret_cast<int32_t*>(constructor + 1);
        codeMatches = ExecutableOwned(detour, server);
    }
    auto* roller = reinterpret_cast<BYTE*>(server) + kRollAffixRva;
    const BYTE rollPrefix[] = {0xB8,0x24,0x10,0,0};
    bool rollMatches = Readable(roller, sizeof(rollPrefix)) && !memcmp(roller, rollPrefix, sizeof(rollPrefix));
    if (!rollMatches && roller[0] == 0xE9)
        rollMatches = ExecutableOwned(roller + 5 + *reinterpret_cast<int32_t*>(roller + 1), server);
    if (!codeMatches || !rollMatches || !addMatches || entry->flag != 0 ||
        !ExecutableOwned(reinterpret_cast<void*>(entry->callback), server)) {
        error = "unexpected constructor, affix roller, ground-item registration or chat callback binding"; return false;
    }
    DWORD old = 0;
    if (!VirtualProtect(entry, sizeof(Entry), PAGE_READWRITE, &old)) { error = "server callback protection denied"; return false; }
    Chat expected = entry->callback;
    originalChat = expected;
    createItem = reinterpret_cast<Create>(constructor);
    rollAffix = reinterpret_cast<RollAffix>(roller);
    auto prior = InterlockedCompareExchangePointer(reinterpret_cast<PVOID volatile*>(&entry->callback),
        reinterpret_cast<PVOID>(ChatHook), reinterpret_cast<PVOID>(expected));
    DWORD ignored = 0;
    bool restored = VirtualProtect(entry, sizeof(Entry), old, &ignored) != 0;
    if (prior != reinterpret_cast<PVOID>(expected) || !restored) { error = "server callback changed or protection restore failed"; return false; }
    return true;
}


json Cached(const std::string& id, const std::string& fingerprint) {
    std::lock_guard<std::mutex> lock(mutex);
    for (const auto& value : requests) if (value->id == id) {
        if (value->fingerprint != fingerprint)
            return Failure("request_id reused for a different server specification or operation");
        if (!value->completed)
            return {{"ok", true}, {"status", "pending"}, {"request_id", id}};
        if (value->portalJob || value->triggerJob || value->retireJob) {
            auto stored = portalReceipts.find(id);
            if (stored != portalReceipts.end()) return stored->second.second;
        }
        return value->result;
    }
    return nullptr;
}

json Submit(const std::shared_ptr<Pending>& pending) {
    std::string error;
    if (!Install(error)) return Failure(error);
    {
        std::lock_guard<std::mutex> lock(mutex);
        if (requests.size() >= 64) {
            auto completed = requests.begin();
            while (completed != requests.end() && !(*completed)->completed) ++completed;
            if (completed == requests.end()) return Failure("too many unresolved server requests");
            requests.erase(completed);
        }
        requests.push_back(pending);
    }
    // S13 frame: message NUL, recipient NUL and zero-length extension.
    BYTE packet[43] = {0x15, 1, 0};
    memcpy(packet + 3, ".lab:", 5);
    memcpy(packet + 8, pending->id.data(), 32);
    if (!D2NET_SendPacket(sizeof(packet), 0, packet)) {
        std::lock_guard<std::mutex> lock(mutex);
        pending->result = Failure("native packet transport rejected the server trigger");
        pending->completed = true;
        return pending->result;
    }
    return {{"ok", true}, {"status", "requested"}, {"request_id", pending->id}};
}

json EnemyRequest(const json& args, ServerMonsters::Operation operation) {
    if (!args.is_object() || !args.contains("request_id") || !args["request_id"].is_string())
        return Failure("request_id is required");
    std::string id = args["request_id"].get<std::string>();
    if (id.size() != 32 || id.find_first_not_of("0123456789abcdef") != std::string::npos)
        return Failure("request_id must be 32 lowercase hex characters");
    const char* kind = operation == ServerMonsters::Operation::Spawn ? "enemies:" :
        operation == ServerMonsters::Operation::Inspect ? "enemy-state:" :
        operation == ServerMonsters::Operation::Observe ? "observation:" : "area-state:";
    std::string fingerprint = kind + args.dump();
    json cached = Cached(id, fingerprint);
    if (!cached.is_null()) return cached;
    ServerMonsters::Request request;
    std::string error;
    if (!ServerMonsters::Parse(args, operation, request, error)) return Failure(error);
    UnitAny* player = D2CLIENT_GetPlayerUnit();
    if (!player || player->dwType != UNIT_PLAYER) return Failure("player unavailable");
    auto pending = std::make_shared<Pending>();
    pending->id = std::move(id);
    pending->fingerprint = std::move(fingerprint);
    pending->playerId = player->dwUnitId;
    pending->monsterJob = std::move(request);
    return Submit(pending);
}
json TraceRequest(const json& args) {
    if (!args.is_object() || !args.contains("request_id") || !args["request_id"].is_string())
        return Failure("request_id is required");
    std::string id = args["request_id"].get<std::string>();
    if (id.size() != 32 || id.find_first_not_of("0123456789abcdef") != std::string::npos)
        return Failure("request_id must be 32 lowercase hex characters");
    std::string fingerprint = "trace:" + args.dump();
    json cached = Cached(id, fingerprint);
    if (!cached.is_null()) return cached;
    UnitAny* player = D2CLIENT_GetPlayerUnit();
    if (!player || player->dwType != UNIT_PLAYER) return Failure("player unavailable");
    auto pending = std::make_shared<Pending>();
    pending->id = std::move(id);
    pending->fingerprint = std::move(fingerprint);
    pending->playerId = player->dwUnitId;
    pending->traceJob = args;
    return Submit(pending);
}
bool PortalNonce(const json& args, std::string& id, std::string& epoch) {
    if (!args.is_object() || !args.contains("request_id") || !args["request_id"].is_string() ||
        !args.contains("expected_epoch") || !args["expected_epoch"].is_string()) return false;
    id = args["request_id"].get<std::string>();
    epoch = args["expected_epoch"].get<std::string>();
    return id.size() == 32 && id.find_first_not_of("0123456789abcdef") == std::string::npos &&
        !epoch.empty() && ObservationTelemetry::MatchesEpoch(epoch);
}
bool PortalArea(UnitAny* player, int expected) {
    return player && player->dwType == UNIT_PLAYER && player->pPath &&
        player->pPath->pRoom1 && player->pPath->pRoom1->pRoom2 &&
        player->pPath->pRoom1->pRoom2->pLevel &&
        player->pPath->pRoom1->pRoom2->pLevel->dwLevelNo == expected;
}
json PortalCache(const std::string& id, const std::string& fingerprint) {
    std::lock_guard<std::mutex> lock(mutex);
    auto existing = portalReceipts.find(id);
    if (existing == portalReceipts.end()) return nullptr;
    if (existing->second.first != fingerprint) return Failure("portal request_id reused");
    return existing->second.second;
}
bool ReservePortalNonce(const std::string& id, const std::string& fingerprint, json receipt) {
    std::lock_guard<std::mutex> lock(mutex);
    if (portalReceipts.size() >= 4096 || portalReceipts.count(id)) return false;
    portalReceipts.emplace(id, std::make_pair(fingerprint, std::move(receipt)));
    return true;
}
void RememberOwned(const std::shared_ptr<Pending>& pending) {
    std::lock_guard<std::mutex> lock(mutex);
    ownedJobs.emplace(pending->id, pending);
}
// An object 60 alone does not identify its destination. Only a portal whose
// constructor receipt belongs to this game epoch can be selected.
int CreatedDestination(DWORD objectId, int source, const std::string& epoch) {
    std::lock_guard<std::mutex> lock(mutex);
    for (const auto& [id, request] : ownedJobs) {
        if (!request->portalJob || !request->completed ||
            request->expectedEpoch != epoch || request->portalJob->first != source)
            continue;
        auto receipt = portalReceipts.find(id);
        if (receipt == portalReceipts.end()) continue;
        const json& result = receipt->second.second;
        if (result.value("ok", false) && result.value("status", "") == "created" &&
            result.value("object_id", json()) == objectId)
            return request->portalJob->second;
    }
    return 0;
}
int CreatedTriggerDestination(DWORD objectId, int source, const std::string& epoch) {
    std::lock_guard<std::mutex> lock(mutex);
    for (const auto& [id, request] : ownedJobs) {
        if (!request->triggerJob || !request->completed ||
            request->expectedEpoch != epoch || request->triggerSource != source ||
            request->townEntry != (source == 1))
            continue;
        auto receipt = portalReceipts.find(id);
        if (receipt != portalReceipts.end() &&
            receipt->second.second.value("status", "") == "created" &&
            receipt->second.second.value("object_id", json()) == objectId)
            return *request->triggerJob;
    }
    return 0;
}
}

namespace ServerSpawns {
bool PreserveNativeMonsterClass(void* game, int area, int monsterClass) {
    if (!game || game != mapMonsterGame || mapMonsterEpoch != zoneEpoch ||
        area < 13 || area > 254 || monsterClass < 0 ||
        !zoneSlots[area].configured) return false;
    const auto& roll = zoneSlots[area].affixes;
    for (unsigned i = 0; i < roll.statCount; ++i)
        if (roll.stats[i].category == 2003 && roll.stats[i].value == monsterClass)
            return true;
    return false;
}
int CombatRunDepth(void* game, int area) {
    if (!game || game != zoneGame || area < 13 || area > 254) return 0;
    const ZoneSlot& zone = zoneSlots[area];
    // Optional event fights are not kill-gated, but their actors still
    // need the same combat curve as ordinary and boss encounters.
    if (!zone.configured || zone.depth < 1 || zone.depth > 99 || !CombatZone(zone.kind)) return 0;
    return zone.absoluteDepth > 99 ? zone.absoluteDepth : zone.depth;
}
int UberRoot(void* game, int area) {
    if (game != zoneGame || area < 13 || area > 254) return -1;
    const auto& zone = zoneSlots[area];
    return zone.configured && BossZone(zone.kind) ? zone.selectedClassId : -1;
}
bool PlayerOwnedMonster(const UnitAny* unit) {
    return unit->dwOwnerType == UNIT_PLAYER && ((unit->dwFlags2 & UNITFLAGEX_OWNED) ||
        (unit->dwOwnerId && unit->dwOwnerId != UINT32_MAX));
}
int LateMonsterLevel(void* game, int area, int depth, UnitAny* unit, unsigned id) {
    if (!depth || CombatRunDepth(game, area) != depth || FindServerMonster(game, id) != unit ||
        PlayerOwnedMonster(unit) || unit->dwMode == NPC_MODE_DEATH || unit->dwMode == NPC_MODE_DEAD ||
        !Readable(unit->pPath, sizeof(Path)) || !Readable(unit->pPath->pRoom1, sizeof(Room1)) ||
        !Readable(unit->pPath->pRoom1->pRoom2, sizeof(Room2)) ||
        !Readable(unit->pPath->pRoom1->pRoom2->pLevel, sizeof(Level)) ||
        unit->pPath->pRoom1->pRoom2->pLevel->dwLevelNo != static_cast<DWORD>(area)) return 0;
    return zoneSlots[area].configuredRow.wMonLvl[0];
}
unsigned TooltipRunDepth() {
    return depthSnapshot.load(std::memory_order_acquire).depth;
}
bool ReplayingCombat(void* game, int area) {
    return game && game == zoneGame && area >= 13 && area <= 254 &&
        zoneSlots[area].configured && zoneSlots[area].replayCombat;
}
void ApplyStockMapMonster(void* game, UnitAny* monster, int area) {
    // The engine rebuilds interrupted rooms with new unit IDs. After the
    // first paid kill, only the once-per-clear reward remains on replay.
    if (monster && ReplayingCombat(game, area)) {
        if (setNativeItemStat) setNativeItemStat(monster, STAT_EXP, 0, 0);
        if (D2COMMON_GetUnitStat(monster, STAT_EXP, 0))
            runError = "could not suppress repeated monster experience";
    }
    // Stock map areas may already have state 0xC6 from PD2's spawn hook.
    // Its own applicator rejects duplicate statlists, so use the same guarded
    // path for our extended IDs and tolerate a prior stock application.
    if (!game || !monster || area < 13 || area > 254 ||
        mapMonsterGame != game || mapMonsterEpoch != zoneEpoch ||
        !zoneSlots[area].configured || !mapMonsterCount)
        return;
    const HMODULE mod = GetModuleHandleA("ProjectDiablo.dll");
    const BYTE* entry = mod ? reinterpret_cast<const BYTE*>(mod) + 0x38aa70 : nullptr;
    if (!entry) return;
    using MonsterApplicator = int (__fastcall*)(void*, UnitAny*, void*, int);
    auto apply = reinterpret_cast<MonsterApplicator>(const_cast<BYTE*>(entry));
    const bool sample = !mapMonsterSampleUnit;
    const int before = sample ? D2COMMON_GetUnitStat(monster, 7, 0) : 0;
    const int attached = apply(game, monster, static_cast<BYTE*>(game) + 0x1df8, area);
    const int after = sample ? D2COMMON_GetUnitStat(monster, 7, 0) : 0;
    StatList* state = D2COMMON_GetStateStatList(monster, 0xc6);
    // Only the actual list proves attachment. A skipped modifier must never
    // stop the unrelated hostile census, kill handling or exit placement.
    if (!state) {
        ++mapMonsterMissing;
        return;
    }
    const auto& roll = zoneSlots[area].affixes;
    bool changed = false;
    for (unsigned i = 0; i < roll.statCount; ++i) {
        const auto& stat = roll.stats[i];
        if (stat.category >= 1000 || stat.category == 76 || stat.layer) continue;
        const int target = static_cast<int>(stat.category);
        const int value = stat.value ? stat.value : 1;
        // Physical-as-extra inserts a lower-ID elemental stat; the stock
        // ordinal layer stamp can then land on this already-effective entry.
        if (D2COMMON_GetStatValueFromStatList(state, target, 0) == value) continue;
        D2COMMON_SetPropertyStat(state, target, 0, static_cast<WORD>(stat.mapStat));
        D2COMMON_SetPropertyStat(state, target, value, 0);
        changed = true;
    }
    if (changed) {
        const BYTE* refresh = reinterpret_cast<const BYTE*>(mod) + 0x30bd90;
        using Refresh = void (__stdcall*)(UnitAny*);
        reinterpret_cast<Refresh>(const_cast<BYTE*>(refresh))(monster);
    }
    if (!attached) ++mapMonsterStockExisting;
    else ++mapMonsterApplied;
    if (sample) {
        mapMonsterSampleUnit = monster->dwUnitId;
        mapMonsterSampleArea = area;
        mapMonsterSampleBefore = before;
        mapMonsterSampleAfter = after;
    }
}
void OnWorldPopulationCompleted() {
    const int active = runArrivalLevel ? runArrivalLevel :
        runStage.load(std::memory_order_acquire);
    void* game = runGame.load(std::memory_order_acquire);
    if (active >= 13 && active <= 254 && active != 20 && game && runPlayer &&
        ObservationTelemetry::MatchesContext(runEpoch, game, runPlayer) &&
        PortalArea(runPlayer, active) && zoneSlots[active].configured &&
        zoneSlots[active].kind == Pending::ZoneKind::Monster &&
        !runWholePopulationReady[active].load(std::memory_order_acquire)) {
        std::string error;
        if (!ServerMonsters::PopulateLevelRooms(game, runPlayer, active, error)) {
            // A room can still be loading. Its native initialized bit prevents
            // a second spawn on retry. Never certify a partial room catalog.
            if (error == "native room population context unavailable" ||
                error == "empty native room catalog" ||
                error == "native room did not finish population" ||
                error == "native room catalog changed") return;
            runError = "complete monster population unavailable: " + error;
            return;
        }
        runWholePopulationReady[active].store(true, std::memory_order_release);
    }
    if (!runArrivalLevel && UberArena(active) && game && runPlayer &&
        runEncounters[active] == 2 && !runCleared[active] &&
        !zoneSlots[active].retiredPresetRooms.empty() && PortalArea(runPlayer, active))
        ReplayUberRooms(game, zoneSlots[active]);
    const int arrival = runArrivalLevel;
    if (arrival == 20 ||
        (arrival >= 13 && arrival <= 254 && zoneSlots[arrival].configured))
        OnPopulationCompleted(arrival);
    const int level = runStage.load(std::memory_order_acquire);
    if (level >= 13 && level <= 254 && PortalArea(runPlayer, level))
        OnPopulationCompleted(level);
    if (runResume.active && runPlayer && PortalArea(runPlayer,
            runStage.load(std::memory_order_acquire)))
        ContinueRunResume(runGame.load(std::memory_order_acquire), runPlayer);
}
void OnPopulationCompleted(int level) {
    if (level < 13 || level > 254 ||
        (level != 20 && !zoneSlots[level].configured)) return;
    if (level != 20 && zoneSlots[level].kind == Pending::ZoneKind::Monster &&
        !runWholePopulationReady[level].load(std::memory_order_acquire)) return;
    void* game = runGame.load(std::memory_order_acquire);
    if (!game || (level != 20 && zoneGame != game) || !runPlayer ||
        !ObservationTelemetry::MatchesContext(runEpoch, game, runPlayer)) return;
    runPopulationReady[level] = true;
    if (runStage.load(std::memory_order_acquire) == level &&
        PortalArea(runPlayer, level)) {
        if (level == 20) CompleteStarterEncounter(game, runPlayer);
        else CompleteArenaEncounter(game, runPlayer, level);
    }
}
struct BossCandidate { int classId = -1, superuniqueId = -1; unsigned act = 5; };
template <typename Visit>
bool ForEachBossCatalog(const char* table, Visit visit, std::string& error) {
    int total = -1;
    for (int offset = 0;;) {
        const json page = ServerMonsters::Catalog(
            {{"table", table}, {"offset", offset}, {"limit", 64}});
        if (!page.value("ok", false)) {
            error = page.value("error", std::string("native boss catalog unavailable"));
            return false;
        }
        if (!page.contains("records") || !page["records"].is_array()) {
            error = "native boss catalog page is malformed";
            return false;
        }
        const int pageTotal = page.value("total", -1);
        if (pageTotal < 0 || pageTotal > 32768 ||
            page.value("offset", -1) != offset ||
            (total >= 0 && pageTotal != total) ||
            offset > pageTotal ||
            offset + static_cast<int>(page["records"].size()) > pageTotal) {
            error = "native boss catalog page boundaries changed";
            return false;
        }
        total = pageTotal;
        for (const json& row : page["records"])
            if (!visit(row, error)) return false;
        const int next = offset + static_cast<int>(page["records"].size());
        if (next == total) return true;
        if (next == offset) {
            error = "native boss catalog page was empty before completion";
            return false;
        }
        offset = next;
    }
}
struct BossSelection {
    void* game = nullptr;
    const sgptDataTable* tables = nullptr;
    std::minstd_rand* random = nullptr;
    unsigned depth = 0;
    int playerLevel = 0;
    unsigned availableActs = 0;
    unsigned candidates = 0;
    unsigned eligibleFinales = 0;
    std::array<std::uint64_t, 512> superuniqueClasses{};
    BossCandidate selected{};
};
unsigned CampaignBossAct(int classId, int superuniqueId) {
    if (superuniqueId >= 0) {
        // S14 SuperUniques hcIdx, including exceptions to campaign row order.
        if (superuniqueId <= 9 || superuniqueId == 20 ||
            superuniqueId == 39 || superuniqueId == 40) return 0;
        if (superuniqueId <= 19) return 1;
        if (superuniqueId <= 31) return 2;
        if ((superuniqueId >= 32 && superuniqueId <= 38) || superuniqueId == 41) return 3;
        if (superuniqueId >= 42 && superuniqueId <= 65) return 4;
        return 5;
    }
    switch (classId) {
    case 156: case 267: case 365: return 0; // Andariel, Blood Raven, Griswold
    case 211: case 229: case 250: return 1; // Duriel, Radament, Summoner
    case 242: return 2; // Mephisto
    case 243: case 256: return 3; // Diablo, Izual
    case 526: case 540: case 541: case 542: case 544: return 4; // Nihlathak, Ancients, Baal
    default: return 5;
    }
}
void ChooseBossCandidate(BossSelection& selection, BossCandidate candidate) {
    candidate.act = CampaignBossAct(candidate.classId, candidate.superuniqueId);
    if (!RoguelikeBosses::HasEligibleArena(
            candidate.classId, candidate.act, selection.availableActs)) return;
    if ((*selection.random)() % ++selection.candidates == 0)
        selection.selected = candidate;
}
bool BossCandidateEligible(const BossSelection& selection,
    const json& row, int classId, int superuniqueId) {
    const auto name = row.find("name");
    if (!selection.tables || !selection.tables->pMonStatsTxt ||
        classId < 0 ||
        static_cast<DWORD>(classId) >= selection.tables->dwMonStatsRecs ||
        name == row.end() || !name->is_string())
        return false;
    const std::string& displayName = name->get_ref<const std::string&>();
    const int nativeLevel = selection.tables->pMonStatsTxt[classId].wLevel;
    return RoguelikeBosses::EligibleCandidate(
        nativeLevel, selection.depth, selection.playerLevel, classId, displayName,
        CampaignBossAct(classId, superuniqueId) < 5);
}
bool ConsiderSuperuniqueBoss(const json& row, BossSelection& selection,
    std::string& detail) {
    if (!row.value("spawnable", false)) return true;
    const int id = row.value("superunique_id", -1);
    const int classId = row.value("class_id", -1);
    const int minGroup = row.value("min_group", -1);
    const int maxGroup = row.value("max_group", -1);
    if (id < 0 || id >= 32768 || classId < 0 || classId >= 32768 ||
        minGroup < 0 || maxGroup < minGroup) {
        detail = "native superunique candidate is malformed";
        return false;
    }
    selection.superuniqueClasses[classId / 64] |=
        std::uint64_t{1} << (classId & 63);
    if (maxGroup > 16 || !BossCandidateEligible(selection, row, classId, id))
        return true;
    if (!row.value("stacks", false)) {
        const size_t byte = 0x1D30 + static_cast<unsigned>(id) / 8;
        if (!Readable(selection.game, byte + 1)) {
            detail = "native superunique encounter bits unavailable";
            return false;
        }
        if (*(static_cast<const BYTE*>(selection.game) + byte) &
            (1u << (static_cast<unsigned>(id) & 7)))
            return true;
    }
    ChooseBossCandidate(selection, {classId, id});
    return true;
}
bool ConsiderBossMonster(const json& row, BossSelection& selection,
    std::string& detail) {
    if (!row.value("spawnable", false) ||
        !row.value("enabled", false) ||
        !row.value("killable", false) ||
        row.value("npc", true) || row.value("town", true))
        return true;
    const int classId = row.value("class_id", -1);
    if (classId < 0 || classId >= 32768) {
        detail = "native boss monster class is malformed";
        return false;
    }
    if ((selection.superuniqueClasses[classId / 64] &
        (std::uint64_t{1} << (classId & 63))) ||
        !BossCandidateEligible(selection, row, classId, -1))
        return true;
    if (RoguelikeBosses::FinaleBit(classId) && RoguelikeBosses::HasEligibleArena(
            classId, CampaignBossAct(classId, -1), selection.availableActs))
        selection.eligibleFinales |= RoguelikeBosses::FinaleBit(classId);
    ChooseBossCandidate(selection, {classId, -1});
    return true;
}
bool SelectBossCandidate(void* game, unsigned depth,
    std::minstd_rand& random, BossCandidate& selected, std::string& error,
    unsigned availableActs, RoguelikeBosses::Formation& formation) {
    sgptDataTable* tables = Tables();
    if (!game || depth == 0 || depth > 99 || !tables ||
        !tables->pMonStatsTxt || !tables->dwMonStatsRecs) {
        error = "boss candidate context or native level table unavailable";
        return false;
    }
    BossSelection selection{};
    selection.game = game;
    selection.tables = tables;
    selection.random = &random;
    selection.depth = depth;
    selection.playerLevel = MarketCharacterLevel();
    selection.availableActs = availableActs;
    if (!ForEachBossCatalog("superuniques",
            [&](const json& row, std::string& detail) {
                return ConsiderSuperuniqueBoss(row, selection, detail);
            }, error))
        return false;
    if (!ForEachBossCatalog("monsters",
            [&](const json& row, std::string& detail) {
                return ConsiderBossMonster(row, selection, detail);
            }, error))
        return false;
    if (!selection.candidates) {
        error = "no compact spawnable boss candidate is available";
        return false;
    }
    selected = selection.selected;
    const int absoluteDepth = NextAbsoluteDepth();
    if (absoluteDepth >= 80) {
        const auto roster = RoguelikeBosses::RollFormation(absoluteDepth, selected.classId,
            selection.eligibleFinales, random() % 100, random);
        formation = {roster[1], roster[2]};
        if (formation.Extras()) selected = {roster[0], -1, CampaignBossAct(roster[0], -1)};
    }
    error.clear();
    return true;
}
bool SelectVanillaEncounterPool(unsigned depth, std::minstd_rand& random,
    const std::array<std::uint16_t, 2>& excludedPrimaries,
    unsigned excludedCount,
    RoguelikeProgression::EncounterSelection& selection,
    int& densityBaseline, std::string& error, unsigned availableActs) {
    selection = {};
    densityBaseline = 0;
    sgptDataTable* table = Tables();
    if (!table || !table->pLevelsTxt || table->dwLevelsRecs < 138 ||
        table->dwLevelsRecs > 1024 ||
        !Readable(table->pLevelsTxt,
            size_t(table->dwLevelsRecs) * sizeof(LevelsTxt)) ||
        !table->pMonStatsTxt || !table->dwMonStatsRecs ||
        table->dwMonStatsRecs > 32768 ||
        !Readable(table->pMonStatsTxt,
            size_t(table->dwMonStatsRecs) * sizeof(MonStatsTxt))) {
        error = "unrecognized loaded vanilla level or monster table";
        return false;
    }
    std::array<RoguelikeProgression::VanillaArea, 137> areas{};
    for (unsigned id = 1; id <= 137; ++id) {
        const LevelsTxt* row = zoneSlots[id].configured ?
            &zoneSlots[id].original : &table->pLevelsTxt[id];
        if (!Readable(row, sizeof(LevelsTxt))) continue;
        auto& area = areas[id - 1];
        area.id = id;
        area.act = row->nAct;
        area.selections = row->dwNumMon & 0xFF;
        for (unsigned difficulty = 0; difficulty < 3; ++difficulty) {
            area.levels[difficulty] = row->wMonLvlEx[difficulty];
            area.densities[difficulty] = row->dwMonDen[difficulty];
        }
        area.normalRoster = row->wMon;
        area.nightmareRoster = row->wNMon;
    }
    const auto spawnable = [table](std::uint16_t classId) {
        if (classId >= table->dwMonStatsRecs ||
            !Readable(table->pMonStatsTxt + classId, sizeof(MonStatsTxt)))
            return false;
        const MonStatsTxt& monster = table->pMonStatsTxt[classId];
        return monster.dwFlags.bEnabled && monster.dwFlags.bKillable &&
            !monster.dwFlags.bNPC && !monster.dwFlags.binTown;
    };
    if (!RoguelikeProgression::SelectVanillaEncounters(
            areas.data(), areas.size(), depth, table->dwMonStatsRecs,
            spawnable, random, selection, excludedPrimaries, excludedCount,
            availableActs)) {
        error = "vanilla progression has no spawnable classes or density";
        return false;
    }
    densityBaseline = static_cast<int>(selection.density);
    error.clear();
    return true;
}
Pending::ZoneKind ZoneKindForOffer(RoguelikeProgression::OfferKind kind) {
    switch (kind) {
    case RoguelikeProgression::OfferKind::Monster:
        return Pending::ZoneKind::Monster;
    case RoguelikeProgression::OfferKind::Market:
        return Pending::ZoneKind::Merchant;
    case RoguelikeProgression::OfferKind::Sanctuary:
        return Pending::ZoneKind::Shrine;
    case RoguelikeProgression::OfferKind::Chest:
        return Pending::ZoneKind::Chest;
    case RoguelikeProgression::OfferKind::Imbue:
        return Pending::ZoneKind::Imbue;
    case RoguelikeProgression::OfferKind::Malus:
        return Pending::ZoneKind::Malus;
    case RoguelikeProgression::OfferKind::TreasureFallen:
        return Pending::ZoneKind::TreasureFallen;
    case RoguelikeProgression::OfferKind::Armory:
        return Pending::ZoneKind::Armory;
    case RoguelikeProgression::OfferKind::EvilUrns:
        return Pending::ZoneKind::EvilUrns;
    case RoguelikeProgression::OfferKind::Boss:
        return Pending::ZoneKind::Boss;
    case RoguelikeProgression::OfferKind::Forge:
        return Pending::ZoneKind::Forge;
    }
    return Pending::ZoneKind::Monster;
}
// An edict may explicitly request another event. Ordinary exits never
// repeat the event just entered, even when that event was a forced boss.
Pending::ZoneKind ForwardKind(Pending::ZoneKind source, Pending::ZoneKind rolled,
    std::optional<Pending::ZoneKind> forced) {
    if (forced) return *forced;
    return rolled == source ? Pending::ZoneKind::Monster : rolled;
}
bool RewardFocusAvailable(const Pending::Zone& zone,
    Pending::RewardFocus focus, std::minstd_rand& random);
// Both initial offers and a scroll reroll use precisely this event/affix
// generator. Its native map-item roller resolves real compiled stock stats;
// a synthetic roll is not counted as a natural monster drop.
bool RollChoiceZone(void* game, int target, unsigned progressed,
    const RoguelikeProgression::EncounterSelection& naturalEncounter,
    int naturalDensityBaseline, std::minstd_rand& random,
    Pending::Zone& zone, std::string& error, bool allowMarket = true,
    std::optional<Pending::ZoneKind> forcedKind = std::nullopt,
    unsigned bossActs = 0, unsigned* sourceAct = nullptr) {
    if (forcedKind && *forcedKind == Pending::ZoneKind::Merchant &&
        !RoguelikeProgression::CanOfferKind(
            RoguelikeProgression::OfferKind::Market, allowMarket)) {
        error = "a Market is already offered in this choice set";
        return false;
    }
    const unsigned eventRoll = random() % RoguelikeProgression::offerBasisPoints;
    const Pending::ZoneKind rolledKind = ZoneKindForOffer(
        RoguelikeProgression::ChooseOfferKind(progressed, eventRoll, allowMarket));
    Pending::ZoneKind kind = ForwardKind(
        zoneSlots[runStage.load(std::memory_order_acquire)].kind, rolledKind, forcedKind);
    BossCandidate boss{};
    RoguelikeBosses::Formation formation{};
    if (kind == Pending::ZoneKind::Boss &&
        !SelectBossCandidate(game, progressed, random, boss, error, bossActs, formation)) {
        if (forcedKind ||
            error != "no compact spawnable boss candidate is available")
            return false;
        kind = Pending::ZoneKind::Monster;
        error.clear();
    }
    RoguelikeAffixes::Roll affixes{};
    if (kind == Pending::ZoneKind::Monster) {
        const unsigned offerDepth = NextAbsoluteDepth();
        affixes = RoguelikeAffixes::Generate(
            offerDepth, mapCatalog.data(), mapCatalogCount, random);
        if (!ResolveMapRoll(game, runPlayer, offerDepth, random, affixes, error)) return false;
    }
    const bool natural = kind == Pending::ZoneKind::Monster;
    if (natural && (!naturalEncounter.count ||
        naturalEncounter.count > naturalEncounter.classes.size())) {
        error = "vanilla monster roster is empty or oversized";
        return false;
    }
    const int monsterClass = natural ? naturalEncounter.classes[0] :
        BossZone(kind) ? boss.classId : 5;
    const int offeredLevel = RoguelikeAffixes::ZoneLevel(progressed, affixes.areaLevel);
    Pending::RewardFocus reward = Pending::RewardFocus::Equipment;
    if (kind == Pending::ZoneKind::Monster) {
        Pending::Zone availabilityZone{};
        availabilityZone.monsterLevel = offeredLevel;
        availabilityZone.depth = static_cast<int>(progressed);
        constexpr std::array<Pending::RewardFocus, 6> focusOptions = {
            Pending::RewardFocus::Equipment,
            Pending::RewardFocus::Socketables,
            Pending::RewardFocus::Unique,
            Pending::RewardFocus::Set,
            Pending::RewardFocus::Jewelry,
            Pending::RewardFocus::Charms
        };
        std::array<Pending::RewardFocus, 6> available{};
        unsigned availableCount = 0;
        for (const Pending::RewardFocus focus : focusOptions)
            if (RewardFocusAvailable(availabilityZone, focus, random))
                available[availableCount++] = focus;
        std::uniform_int_distribution<unsigned> roll(
            0, RoguelikeLoot::kBasisPoints - 1);
        reward = RoguelikeLoot::RewardFocusForRoll(
            available.data(), availableCount, roll(random), progressed);
    }
    BYTE otherShrine = 0, secondOtherShrine = 0;
    if (kind == Pending::ZoneKind::Shrine) {
        otherShrine = static_cast<BYTE>(6 + random() % 10);
        secondOtherShrine = static_cast<BYTE>(6 + random() % 9);
        if (secondOtherShrine >= otherShrine) ++secondOtherShrine;
    }
    zone = Pending::Zone{target, monsterClass, offeredLevel,
        natural ? RoguelikeAffixes::NativeDensity(
            naturalDensityBaseline, affixes.densityPercent) : 0,
        natural ? affixes.magicFind : 0, static_cast<int>(progressed), affixes,
        kind, otherShrine, reward, boss.superuniqueId, secondOtherShrine};
    zone.bossFormation = formation;
    if (natural) {
        zone.monsterClassCount = naturalEncounter.count;
        for (unsigned index = 0; index < naturalEncounter.count; ++index)
            zone.monsterClasses[index] = naturalEncounter.classes[index];
    }
    if (kind == Pending::ZoneKind::Merchant)
        zone.marketAct = std::uniform_int_distribution<int>(1, 5)(random);
    zone.densityBaseline = natural ? naturalDensityBaseline : 0;
    ApplyZoneFocus(zone, MarketCharacterLevel() >= 99);
    if (sourceAct) *sourceAct = BossZone(kind) ? boss.act : naturalEncounter.sourceActs[0];
    return true;
}
unsigned ArenaTheme(const sgptDataTable& table, int level) {
    const LevelsTxt& row = zoneSlots[level].configured ?
        zoneSlots[level].original : table.pLevelsTxt[level];
    // Campaign palettes are visual theme tags, not the arena's engine Act.
    return row.nPal;
}
bool HasCampaignThemes(const sgptDataTable& table) {
    if (table.dwLevelsRecs <= 254 ||
        !Readable(table.pLevelsTxt, 255 * sizeof(LevelsTxt))) return false;
    unsigned acts = 0;
    for (int level = 138; level <= 254; ++level)
        acts |= RoguelikeProgression::ActBit(ArenaTheme(table, level));
    return acts == RoguelikeProgression::allCampaignActs;
}
bool ReadArenaLayouts(const sgptDataTable& table, ArenaLayouts& layouts) {
    // Compiled LvlPrest: LevelId=0x04, Files=0x40, File1=0x44 (60 bytes).
    constexpr size_t size = 0x1B0;
    const auto* presets = table.pLvlPrest;
    if (!presets || table.dwLvlPrestRecs < 121 || table.dwLvlPrestRecs > 8192 ||
        !Readable(presets, size * table.dwLvlPrestRecs)) return false;
    std::array<std::string_view, 121> files{};
    layouts.ids.fill(-1);
    unsigned count = 0, populated = 0;
    for (DWORD i = 0; i < table.dwLvlPrestRecs; ++i) {
        const BYTE* row = presets + size * i;
        const DWORD level = *reinterpret_cast<const DWORD*>(row + 4);
        if (!RoguelikeProgression::IsArenaRow(level) || UberArena(level)) continue;
        if (layouts.ids[level] >= 0 || *reinterpret_cast<const DWORD*>(row + 0x40) != 1)
            return false;
        const char* path = reinterpret_cast<const char*>(row + 0x44);
        const size_t length = strnlen_s(path, 60);
        if (length < 5 || length >= 60 || _stricmp(path + length - 4, ".ds1") != 0)
            return false;
        const std::string_view file(path, length);
        const auto match = std::find(files.begin(), files.begin() + count, file);
        layouts.ids[level] = static_cast<int>(match - files.begin());
        DWORD width, height;
        if (!AuthoredMapDimensions(table, level, width, height)) return false;
        const auto tiles = std::uint64_t(width) * height;
        layouts.tiles[level] = tiles;
        const auto* preset = zoneSlots[level].preset;
        layouts.eventPreset[level] = preset && file == preset->path &&
            width == preset->width && height == preset->height;
        layouts.summit[level] = width == RoguelikeSummitGeometry::kWidthTiles &&
            height == RoguelikeSummitGeometry::kHeightTiles && RoguelikeSummitGeometry::CompiledSummitPreset(file);
        layouts.fortress[level] = width == RoguelikeSummitGeometry::kFortressWidth &&
            height == RoguelikeSummitGeometry::kFortressHeight && file == RoguelikeSummitGeometry::kFortressPath;
        layouts.tinyEncounter[level] = RoguelikeSummitGeometry::CompiledTinyEncounterPreset(file, width, height);
        layouts.smallEncounter[level] = RoguelikeSummitGeometry::CompiledSmallEncounterPreset(file, width, height);
        if (match == files.begin() + count) files[count++] = file;
        ++populated;
    }
    return populated == 117;
}

bool EventLayoutMatches(const ArenaLayouts& layouts, int level, Pending::ZoneKind kind, bool legacySummit) {
    if (kind == Pending::ZoneKind::Forge) return layouts.summit[level];
    if (zoneSlots[level].configured && zoneSlots[level].preset)
        return kind == zoneSlots[level].kind && layouts.eventPreset[level];
    if (legacySummit && (kind == Pending::ZoneKind::Chest || kind == Pending::ZoneKind::Shrine))
        return level >= 138 && layouts.tiles[level] && layouts.tiles[level] <= 144;
    return ImmediateThreeChoices(kind) &&
        (legacySummit ? layouts.summit[level] : NeedsExtendedSlot(kind) ?
            bool(layouts.tinyEncounter[level]) : bool(layouts.smallEncounter[level]));
}
bool EventMapBound(int level, Pending::ZoneKind kind, bool legacySummit, const Level* live,
    const RoguelikeSummitGeometry::EncounterPreset** smallPreset) {
    const sgptDataTable* table = Tables();
    if (!IsRunArenaLevel(level) || !table) return false;
    ArenaLayouts layouts;
    if (!ReadArenaLayouts(*table, layouts) || !EventLayoutMatches(layouts, level, kind, legacySummit))
        return false;
    if (smallPreset) *smallPreset = layouts.smallEncounter[level];
    if (!live) return true;
    DWORD width, height;
    return live->dwLevelNo == static_cast<DWORD>(level) && AuthoredMapDimensions(*table, level, width, height) &&
        width == live->dwSizeX && height == live->dwSizeY;
}
RoguelikeProgression::OfferArenas AvailableOfferArenas(UnitAny* player,
    std::minstd_rand& random, const sgptDataTable& table, bool themed,
    const ArenaLayouts* layouts, const std::array<bool, 255>& offered) {
    using RoguelikeProgression::ArenaVisit;
    RoguelikeProgression::OfferArenas pool;
    const int previousDepth = NextAbsoluteDepth() - 2;
    for (int target = 13; target <= 254; ++target) {
        if (target == 17) target = 138;
        const auto& slot = zoneSlots[target];
        const bool reusable = ReusableArena(target);
        bool available = !offered[target] &&
            (reusable || FreshRunArenaAvailable(player, target));
        if (slot.preset) {
            Pending::Zone installed{};
            installed.kind = slot.kind;
            installed.marketAct = slot.townAct;
            available = available && reusable && layouts && layouts->eventPreset[target] &&
                EventMap(installed) == slot.preset;
        } else if (!available) continue;
        const auto tiles = layouts ? layouts->tiles[target] : AuthoredMapTiles(table, target);
        const auto visit = !reusable ? ArenaVisit::Fresh :
            slot.absoluteDepth == previousDepth ? ArenaVisit::Previous : ArenaVisit::Retired;
        pool.Add({target, themed ? ArenaTheme(table, target) : 0u,
            layouts ? layouts->ids[target] : -1,
            RoguelikePortalLabels::IsNonLargeMap(tiles),
            tiles > 0 && tiles <= 144, layouts && layouts->summit[target],
            layouts && layouts->tinyEncounter[target], visit, slot.preset,
            layouts && layouts->smallEncounter[target]}, available);
    }
    pool.Shuffle(random);
    using namespace RoguelikeSummitGeometry;
    for (const auto* preset : {&kImbueHall, &kBarracks})
        pool.ReserveEventHost(*preset, true);
    for (const auto& town : kTowns) pool.ReserveEventHost(town, false);
    return pool;
}
bool TestEventDestinationAvailable(UnitAny* player, const Pending::Zone& zone) {
    const auto* table = Tables();
    ArenaLayouts layouts;
    if (!table || !ReadArenaLayouts(*table, layouts)) return false;
    const auto& slot = zoneSlots[zone.level];
    if (slot.configured && (slot.preset != EventMap(zone) ||
        (slot.preset && (slot.kind != zone.kind || !layouts.eventPreset[zone.level])) ||
        (zone.kind == Pending::ZoneKind::Merchant && slot.townAct != zone.marketAct) ||
        // Lab portals can explicitly exercise combat on an unused Summit.
        // Repeating that test must not let a bound Forge become a combat map.
        (layouts.summit[zone.level] && SummitEvent(slot.kind) &&
            zone.kind != Pending::ZoneKind::Forge))) return false;
    if (SummitEvent(zone.kind) &&
        !EventLayoutMatches(layouts, zone.level, zone.kind, false)) return false;
    if (!RequiresThreeExits(zone.kind)) return true;
    std::array<bool, 255> excluded{};
    excluded[zone.level] = true;
    std::minstd_rand random;
    return AvailableOfferArenas(player, random, *table, false, &layouts, excluded)
        .HasForwardArenas(3);
}
RoguelikeProgression::ArenaUsage ArenaUsageForZone(Pending::ZoneKind kind) {
    using RoguelikeProgression::ArenaUsage;
    if (kind == Pending::ZoneKind::Forge) return ArenaUsage::Summit;
    if (ImmediateThreeChoices(kind) && !NeedsExtendedSlot(kind)) return ArenaUsage::SmallEncounter;
    if (NeedsExtendedSlot(kind)) return ArenaUsage::TinyEvent;
    return ArenaUsage::Combat;
}
int TakeZoneArena(RoguelikeProgression::OfferArenas& pool,
    const Pending::Zone& zone, bool themed, unsigned sourceAct,
    std::minstd_rand& random) {
    using RoguelikeProgression::ArenaUsage;
    const auto* preset = EventMap(zone);
    // Random encounters share their terrain with combat and need one extra slot.
    if (RequiresThreeExits(zone.kind) && !pool.HasForwardArenas(preset ? 3 : 4)) return 0;
    auto usage = ArenaUsageForZone(zone.kind);
    const bool boss = BossZone(zone.kind);
    if (boss && (zone.classId == 998 ||
            RoguelikeBosses::Roster(zone.classId, zone.bossFormation)[1] >= 0))
        usage = ArenaUsage::SpaciousCombat;
    const bool preferCompact = boss ||
        (zone.kind == Pending::ZoneKind::Monster &&
            RoguelikePortalLabels::IsSparseDensity(zone.density));
    const bool combat = usage == ArenaUsage::Combat || usage == ArenaUsage::SpaciousCombat;
    return pool.TakeLayout(combat ? (themed ? sourceAct : 0u) : 5u,
        random, preferCompact, usage, preset);
}

void RollForwardOffers(void* game, int level, unsigned choiceCount, bool threeExits,
    std::array<Pending::Zone, 3>& offers, unsigned& plannedCount) {
    const auto* table = Tables();
    ArenaLayouts layouts{};
    if (!table || !table->pLevelsTxt) {
        runError = "arena theme table unavailable"; return;
    }
    const bool themed = HasCampaignThemes(*table);
    const bool layoutsVerified = ReadArenaLayouts(*table, layouts);
    if (themed && !layoutsVerified) {
        runError = "compiled arena layout inventory is unverified"; return;
    }
    std::string catalogError;
    if (!MapCatalog(catalogError)) {
        runError = "stock map-affix catalog rejected: " + catalogError; return;
    }
    const DWORD frame = *reinterpret_cast<const DWORD*>(
        reinterpret_cast<const BYTE*>(game) + 0xA8);
    std::minstd_rand random(GetTickCount() ^ frame ^ (level * 2654435761u));
    // Keep Forge's optional roll from perturbing existing non-Forge choices.
    std::minstd_rand forgeRandom(
        GetTickCount() ^ frame ^ (level * 2654435761u) ^ 0x9e3779b9u);
    // A natural clear may follow one or more lab offers on the same floor.
    const auto offered = OfferedDestinations(level);
    auto pool = AvailableOfferArenas(runPlayer, random, *table, themed,
        layoutsVerified ? &layouts : nullptr, offered);
    if (!pool.AvailableActs() && std::any_of(offered.begin(), offered.end(),
            [](bool reserved) { return reserved; })) return; // Existing exits remain usable.
    const unsigned progressed = NextOfferDepth();
    const int absoluteDepth = NextAbsoluteDepth();
    std::array<std::uint16_t, 2> primaryClasses{};
    // A natural boss normally replaces the set. The optional Summit events
    // keep it in its rolled slot so all three forward paths stay available on entry.
    bool marketAllowed = true;
    Pending::Zone forgeOfferZone{};
    forgeOfferZone.kind = Pending::ZoneKind::Forge;
    forgeOfferZone.classId = 5;
    forgeOfferZone.forgeSelection = -1;
    forgeOfferZone.monsterLevel = 1;
    forgeOfferZone.depth = static_cast<int>(progressed);
    std::array<bool, RoguelikeProgression::forgeEffectCount> forgeExcluded{};
    std::string forgeEligibilityError;
    const bool forgeHasTome = ForgeEligibleEffects(runPlayer, forgeExcluded,
        forgeEligibilityError);
    const bool forgeHasChoices = forgeHasTome &&
        std::any_of(forgeExcluded.begin(), forgeExcluded.end(),
            [](bool excluded) { return !excluded; });
    const bool forgeOffered = zoneSlots[level].kind != Pending::ZoneKind::Forge &&
        forgeHasChoices &&
        RoguelikeProgression::RollForgeOffer(progressed, forgeRandom);
    const bool firstForge = forgeOffered && progressed == RoguelikeProgression::firstForgeDepth;
    // Place the milestone first so a later obstructed tile cannot hide it.
    const unsigned forgeIndex = forgeOffered && !firstForge ?
        std::uniform_int_distribution<unsigned>(0, choiceCount - 1)(forgeRandom) : 0;
    for (unsigned index = 0; index < choiceCount; ++index) {
        const unsigned availableActs = pool.AvailableActs();
        if (!availableActs) {
            if (!plannedCount) runError = "run has no compatible destinations";
            break;
        }
        const unsigned acts = themed ? availableActs : RoguelikeProgression::allCampaignActs;
        RoguelikeProgression::EncounterSelection encounter{};
        int densityBaseline = 0;
        std::string encounterError;
        if (!SelectVanillaEncounterPool(progressed, random, primaryClasses,
                index, encounter, densityBaseline, encounterError, acts)) {
            if (!plannedCount)
                runError = "vanilla encounter progression rejected: " + encounterError;
            break;
        }
        if (index < primaryClasses.size()) primaryClasses[index] = encounter.classes[0];
        unsigned sourceAct = encounter.sourceActs[0];
        Pending::Zone zone{};
        std::string rollError;
        std::optional<Pending::ZoneKind> forced;
        if (level == 20 && index == 0) forced = Pending::ZoneKind::Merchant;
        if (!RollChoiceZone(game, 0, progressed, encounter, densityBaseline,
                random, zone, rollError, marketAllowed, forced,
                themed ? acts : 0, &sourceAct)) {
            if (!plannedCount) runError = "stock map-affix roll failed: " + rollError;
            break;
        }
        int target = 0;
        if (forgeOffered && index == forgeIndex && (firstForge || !BossZone(zone.kind))) {
            target = TakeZoneArena(pool, forgeOfferZone, themed, sourceAct, random);
            if (target) zone = forgeOfferZone;
        }
        if (!target) target = TakeZoneArena(pool, zone, themed, sourceAct, random);
        if (!target && ArenaUsageForZone(zone.kind) !=
                RoguelikeProgression::ArenaUsage::Combat) {
            if (!RollChoiceZone(game, 0, progressed, encounter, densityBaseline,
                    random, zone, rollError, marketAllowed, Pending::ZoneKind::Monster,
                    themed ? acts : 0, &sourceAct)) {
                if (!plannedCount) runError = "fallback monster roll failed: " + rollError;
                break;
            }
            target = TakeZoneArena(pool, zone, themed, sourceAct, random);
        }
        if (!target) {
            if (!plannedCount) runError = "no eligible destination for the rolled encounter";
            break;
        }
        zone.level = target;
        zone.absoluteDepth = absoluteDepth;
        if (BossZone(zone.kind) && !threeExits && !firstForge) {
            offers[0] = zone;
            plannedCount = 1;
            break;
        }
        offers[plannedCount++] = zone;
        marketAllowed = marketAllowed && zone.kind != Pending::ZoneKind::Merchant;
    }
    if (threeExits && plannedCount != 3) {
        if (runError.empty()) runError = "event could not reserve all three forward destinations";
        return;
    }
}
void OfferChoices(void* game, int level, const RunLayout* supplied) {
    runChoicePlacementPending.store(false, std::memory_order_release);
    if (!runError.empty() || level < 0 || level >= 255 || runRouteNext[level] >= 0)
        return;
    if (!runPlayer || !runPlayer->pPath) {
        runError = "choice layout has no current run player"; return;
    }
    const bool threeExits = RequiresThreeExits(zoneSlots[level].kind);
    const auto kind = zoneSlots[level].kind;
    const bool fixedExits = kind == Pending::ZoneKind::Armory || kind == Pending::ZoneKind::Imbue ||
        kind == Pending::ZoneKind::EvilUrns || kind == Pending::ZoneKind::Shrine ||
        kind == Pending::ZoneKind::TreasureFallen ||
        (kind == Pending::ZoneKind::Chest && runEncounters[level] != kEncounterDegraded);
    Room1* current = D2COMMON_GetRoomFromUnit(runPlayer);
    RunLayout planned{}, summitPlan{};
    if (!supplied && (SummitEvent(kind) || fixedExits) &&
        PlanSummitForgeLayout(current, runPlayer, level, 0, summitPlan))
        supplied = &summitPlan;
    const unsigned choiceCount = PlanClearChoices(current, runPlayer, planned, supplied, fixedExits);
    const bool restoring = runResume.active && runResume.rootLevel == level;
    const unsigned savedCount = restoring ? static_cast<unsigned>(runResume.offers.size()) : 0;
    if (!choiceCount || savedCount > choiceCount || (threeExits && choiceCount < 3)) {
        runChoicePlacementPending.store(true, std::memory_order_release);
        return;
    }
    std::array<Pending::Zone, 3> offers{};
    unsigned plannedCount = savedCount;
    if (plannedCount) {
        std::copy(runResume.offers.begin(), runResume.offers.end(), offers.begin());
    } else {
        RollForwardOffers(game, level, choiceCount, threeExits, offers, plannedCount);
        if (!runError.empty()) return;
    }
    for (unsigned index = 0; index < plannedCount; ++index) {
        const auto& zone = offers[index];
        auto choice = std::make_shared<Pending>();
        choice->offerIndex = static_cast<int>(index);
        choice->id = "native-choice:" + runEpoch + ":" +
            std::to_string(++runChoiceSerial);
        choice->expectedEpoch = runEpoch;
        choice->runSerial = runActiveSerial;
        choice->playerId = runPlayer->dwUnitId;
        choice->triggerSource = level;
        choice->triggerJob = zone.level;
        choice->zoneJob = zone;
        json result = CreateTrigger(game, runPlayer, *choice,
            &planned.portals[index], planned.portalRooms[index] ?
                planned.portalRooms[index] : planned.portalRoom);
        if (!result.value("ok", false) || !result.contains("object_id") ||
            !result["object_id"].is_number_unsigned()) {
            if (result.value("status", "") == "tile_obstructed") {
                // The factory wasn't called. Keep earlier usable exits, or
                // replan from scratch when even the first tile was blocked.
                if (index == 0)
                    runChoicePlacementPending.store(true, std::memory_order_release);
            } else if (result.value("status", "") == "uncertain" || index == 0) {
                if (runError.empty()) runError = "choice creation failed on a certified clear";
            }
            return;
        }
        choice->completed = true;
        choice->result = result;
        {
            std::lock_guard<std::mutex> lock(mutex);
            ownedJobs.emplace(choice->id, choice);
            portalReceipts.emplace(choice->id, std::make_pair("native-clear", result));
        }
        AbyssTelemetry::recorder.Update([&](auto& r) {
            r.Show(savedCount ? AbyssTelemetry::Restore : AbyssTelemetry::Offer,
                AbyssTelemetry::Describe(zone, choice->offerIndex));
        });
    }
}
// Event rerolls can replace a destination when its layout cannot host the event.
bool RerollZoneKind(RoguelikeLoot::RerollEffect effect,
    Pending::ZoneKind& kind) {
    switch (effect) {
    case RoguelikeLoot::RerollEffect::BossZone:
        kind = Pending::ZoneKind::Boss; return true;
    case RoguelikeLoot::RerollEffect::MerchantZone:
        kind = Pending::ZoneKind::Merchant; return true;
    case RoguelikeLoot::RerollEffect::ShrineZone:
        kind = Pending::ZoneKind::Shrine; return true;
    case RoguelikeLoot::RerollEffect::ChestZone:
        kind = Pending::ZoneKind::Chest; return true;
    default:
        return false;
    }
}
bool RerollRewardFocus(RoguelikeLoot::RerollEffect effect,
    Pending::RewardFocus& focus) {
    switch (effect) {
    case RoguelikeLoot::RerollEffect::EquipmentReward:
        focus = Pending::RewardFocus::Equipment; return true;
    case RoguelikeLoot::RerollEffect::SocketablesReward:
        focus = Pending::RewardFocus::Socketables; return true;
    case RoguelikeLoot::RerollEffect::UniqueReward:
        focus = Pending::RewardFocus::Unique; return true;
    case RoguelikeLoot::RerollEffect::SetReward:
        focus = Pending::RewardFocus::Set; return true;
    case RoguelikeLoot::RerollEffect::JewelryReward:
        focus = Pending::RewardFocus::Jewelry; return true;
    case RoguelikeLoot::RerollEffect::CharmsReward:
        focus = Pending::RewardFocus::Charms; return true;
    default:
        return false;
    }
}
const char* RerollEffectName(RoguelikeLoot::RerollEffect effect) {
    switch (effect) {
    case RoguelikeLoot::RerollEffect::Random: return "random";
    case RoguelikeLoot::RerollEffect::BossZone: return "boss_zone";
    case RoguelikeLoot::RerollEffect::MerchantZone: return "merchant_zone";
    case RoguelikeLoot::RerollEffect::ShrineZone: return "shrine_zone";
    case RoguelikeLoot::RerollEffect::ChestZone: return "chest_zone";
    case RoguelikeLoot::RerollEffect::EquipmentReward: return "equipment";
    case RoguelikeLoot::RerollEffect::SocketablesReward: return "socketables";
    case RoguelikeLoot::RerollEffect::UniqueReward: return "unique";
    case RoguelikeLoot::RerollEffect::SetReward: return "set";
    case RoguelikeLoot::RerollEffect::JewelryReward: return "jewelry";
    case RoguelikeLoot::RerollEffect::CharmsReward: return "charms";
    default: return "invalid";
    }
}
bool RewardFocusAvailable(const Pending::Zone& zone,
    Pending::RewardFocus focus, std::minstd_rand& random) {
    if (focus == Pending::RewardFocus::Equipment) return true;
    const int itemLevel = RoguelikeLoot::RewardItemLevel(
        zone.monsterLevel, zone.depth, zone.testOnly);
    const int playerLevel = MarketCharacterLevel();
    Pending candidate;
    candidate.quality = 2;
    int sockets = 0;
    RoguelikeLoot::BaseKind kind = RoguelikeLoot::BaseKind::Equipment;
    switch (focus) {
    case Pending::RewardFocus::Socketables:
        sockets = 1;
        break;
    case Pending::RewardFocus::Unique:
        candidate.quality = 7;
        break;
    case Pending::RewardFocus::Set:
        candidate.quality = 5;
        break;
    case Pending::RewardFocus::Jewelry:
        kind = RoguelikeLoot::BaseKind::Jewelry;
        break;
    case Pending::RewardFocus::Charms:
        kind = RoguelikeLoot::BaseKind::Charm;
        break;
    case Pending::RewardFocus::Equipment:
        return true;
    }
    using RoguelikeLoot::NamedRewardSource;
    const auto source = focus == Pending::RewardFocus::Unique || focus == Pending::RewardFocus::Set ?
        NamedRewardSource::Dedicated : NamedRewardSource::Other;
    return SelectReward(candidate, itemLevel, playerLevel, false,
        static_cast<DWORD>(random()), sockets, kind, 0, nullptr, nullptr, 0, source);
}
bool IsSiblingMarketOffer(const std::string& id,
    const std::shared_ptr<Pending>& candidate, const Pending& choice) {
    return candidate && id != choice.id && candidate->zoneJob &&
        candidate->runSerial == choice.runSerial &&
        !candidate->zoneJob->testOnly &&
        candidate->zoneJob->kind == Pending::ZoneKind::Merchant;
}
bool RerollOfferedChoice(void* game, UnitAny* player,
    const std::shared_ptr<Pending>& choice, DWORD objectId, const ArmedReroll& armed) {
    const DWORD itemId = armed.itemId;
    const auto effect = armed.effect;
    const auto* ticket = armed.uber.ticket;
    UnitAny* item = FindRolledItem(game, itemId);
    const ItemsTxt* itemText = item ?
        D2COMMON_GetItemText(item->dwTxtFileNo) : nullptr;
    UnitAny* object = FindServerObject(game, objectId);
    if (!player || !choice ||
        !item || !Readable(item->pItemData, sizeof(ItemData)) ||
        !Readable(itemText, sizeof(ItemsTxt)) ||
        RoguelikeLoot::RerollEffectForCode(itemText->szCode) != effect ||
        !OwnedUseItem(game, player, itemId, itemText->szCode) ||
        !object || !choice->zoneJob || !choice->triggerJob ||
        UberOffer(*choice->zoneJob) ||
        (ticket && !armed.uber.Matches(RoguelikeUber::TicketForCode(itemText->szCode),
            UberTicketTier(item), runActiveSerial)) ||
        choice->triggerSource < 0 || choice->triggerSource >= 255 ||
        !Readable(object->pObjectPath, sizeof(ObjectPath)) ||
        !Readable(object->pObjectPath->pRoom1, sizeof(Room1)) ||
        !Readable(object->pObjectPath->pRoom1->pRoom2, sizeof(Room2)) ||
        !Readable(object->pObjectPath->pRoom1->pRoom2->pLevel, sizeof(Level)) ||
        object->pObjectPath->pRoom1->pRoom2->pLevel->dwLevelNo !=
            static_cast<DWORD>(choice->triggerSource) ||
        D2COMMON_GetUnitDistance(player, object) >= 9 ||
        !ObservationTelemetry::MatchesContext(choice->expectedEpoch, game, player) ||
        choice->expectedEpoch != runEpoch ||
        runStage.load(std::memory_order_acquire) != choice->triggerSource ||
        !runCleared[choice->triggerSource] || !runError.empty() ||
        !TargetAvailable(player, *choice->triggerJob)) return false;
    bool uberAlreadyOffered = false;
    bool marketAlreadyOffered = false;
    std::array<bool, 255> offered{};
    {
        std::lock_guard<std::mutex> lock(mutex);
        const auto selected = selectedTriggerEpochBySource.find(choice->triggerSource);
        const auto name = choiceNames.find(objectId);
        const auto receipt = portalReceipts.find(choice->id);
        if ((selected != selectedTriggerEpochBySource.end() &&
             selected->second == choice->expectedEpoch) ||
            name == choiceNames.end() || receipt == portalReceipts.end() ||
            name->second.playerId != player->dwUnitId ||
            name->second.epoch != choice->expectedEpoch ||
            receipt->second.second.value("object_id", json()) != objectId)
            return false;
        for (const auto& [id, job] : ownedJobs) {
            if (!job->completed || !job->triggerJob ||
                job->expectedEpoch != choice->expectedEpoch ||
                job->runSerial != choice->runSerial ||
                job->triggerSource != choice->triggerSource ||
                *job->triggerJob < 0 || *job->triggerJob >= 255)
                continue;
            marketAlreadyOffered |= IsSiblingMarketOffer(id, job, *choice);
            uberAlreadyOffered |= job->zoneJob && UberOffer(*job->zoneJob);
            offered[*job->triggerJob] = true;
        }
    }
    const DWORD frame = *reinterpret_cast<const DWORD*>(
        reinterpret_cast<const BYTE*>(game) + 0xA8);
    std::minstd_rand random(GetTickCount() ^ frame ^ (itemId * 2654435761u));
    const int oldTarget = *choice->triggerJob;
    int newTarget = oldTarget;
    Pending::Zone newZone{};
    Pending::ZoneKind zoneKind{};
    Pending::RewardFocus rewardFocus{};
    const bool randomZone = effect == RoguelikeLoot::RerollEffect::Random;
    if (ticket) {
        if (!PrepareUberOffer(armed.uber, *choice, offered, newZone)) return false;
        TargetStatus status;
        if (!TargetAvailable(player, newZone.level, &status)) {
            // A companion can still have a target while leaving the previous
            // event. Try the full certified retirement again before spending.
            auto& prior = zoneSlots[newZone.level];
            if (!status.listVerified || !status.sourceFound || !status.target ||
                runRetiredDestinations[newZone.level] || !runUsedAreas[newZone.level] ||
                !prior.configured || prior.recycleError.empty() || !runCleared[newZone.level] ||
                !PortalArea(player, choice->triggerSource)) return false;
            if (!status.generated) {
                prior.retiredPresetRooms.clear();
                D2COMMON_InitLevel(status.target);
            }
            RetireEncounter(game, player, newZone.level);
            if (!TargetAvailable(player, newZone.level)) return false;
        }
        newTarget = newZone.level;
    } else if (randomZone || RerollZoneKind(effect, zoneKind)) {
        const auto* themeTable = Tables();
        if (!themeTable || !themeTable->pLevelsTxt) return false;
        const bool themed = HasCampaignThemes(*themeTable);
        ArenaLayouts layouts{};
        const bool layoutsVerified = ReadArenaLayouts(*themeTable, layouts);
        if (themed && !layoutsVerified) return false;
        // A random scroll promises a new destination. Edicts may keep the
        // old one, but even a Boss edict must not turn a bound town into combat.
        offered[oldTarget] = randomZone;
        auto pool = AvailableOfferArenas(player, random, *themeTable, themed,
            layoutsVerified ? &layouts : nullptr, offered);
        const unsigned acts = themed ? pool.AvailableActs() :
            RoguelikeProgression::allCampaignActs;
        RoguelikeProgression::EncounterSelection encounter{};
        int densityBaseline = 0;
        std::string error;
        if (randomZone && (!SelectVanillaEncounterPool(choice->zoneJob->depth, random,
                {}, 0, encounter, densityBaseline, error, acts) || !MapCatalog(error)))
            return false;
        unsigned sourceAct = encounter.sourceActs[0];
        if (!RollChoiceZone(game, 0, choice->zoneJob->depth,
                encounter, densityBaseline, random, newZone, error,
                !marketAlreadyOffered, randomZone ? std::nullopt : std::optional{zoneKind},
                themed ? acts : 0, &sourceAct)) return false;
        newTarget = TakeZoneArena(pool, newZone, themed, sourceAct, random);
        if (!newTarget) return false;
        newZone.level = newTarget;
    } else if (RerollRewardFocus(effect, rewardFocus)) {
        if (choice->zoneJob->kind != Pending::ZoneKind::Monster &&
            !BossZone(choice->zoneJob->kind)) return false;
        newZone = *choice->zoneJob;
        newZone.reward = rewardFocus;
        ApplyZoneFocus(newZone, MarketCharacterLevel() >= 99);
        if (!RewardFocusAvailable(newZone, rewardFocus, random)) return false;
    } else {
        return false;
    }
    newZone.absoluteDepth = NextAbsoluteDepth();
    const bool boss = BossZone(newZone.kind);
    if (BossZone(choice->zoneJob->kind) && !boss) return false;
    sgptDataTable* tables = Tables();
    if (!tables || !tables->pMonStatsTxt ||
        static_cast<DWORD>(newZone.classId) >= tables->dwMonStatsRecs ||
        !Readable(tables->pMonStatsTxt + newZone.classId, sizeof(MonStatsTxt)))
        return false;
    const wchar_t* monsterName =
        D2LANG_GetLocaleText(tables->pMonStatsTxt[newZone.classId].wNameStr);
    if (!monsterName || !Readable(monsterName, sizeof(wchar_t)) ||
        wcsnlen_s(monsterName, 48) == 48) return false;
    ChoiceName replacement{choice->playerId, choice->triggerSource,
        choice->expectedEpoch, {}};
    if (!FormatChoiceName(replacement.text, monsterName, newZone, false, *tables, newTarget))
        return false;
    // Ticket conversion changes only the targeted exit. An ordinary boss
    // reroll must not retire a sibling the player already paid for.
    const bool retireSiblings = boss && !ticket;
    if (retireSiblings && (uberAlreadyOffered || !RemoveRunOwnedObjects(game, player,
            choice->triggerSource, false, object).value("ok", false))) return false;
    if (!ConsumeRunItem(game, player, item, itemText->szCode)) return false;
    if (ticket && !itemText->bstackable && FindRolledItem(game, itemId)) return false;
    if (retireSiblings && !RemoveRunOwnedObjects(game, player, choice->triggerSource,
            true, object).value("ok", false)) {
        runError = "boss portal sibling retirement uncertain";
        return false;
    }
    {
        std::lock_guard<std::mutex> lock(mutex);
        if (retireSiblings) {
            for (auto it = ownedJobs.begin(); it != ownedJobs.end();) {
                const auto& sibling = it->second;
                if (sibling != choice && sibling->triggerJob && !sibling->townEntry &&
                    sibling->triggerSource == choice->triggerSource &&
                    sibling->expectedEpoch == choice->expectedEpoch &&
                    sibling->runSerial == choice->runSerial) {
                    if (sibling->fingerprint.empty()) portalReceipts.erase(it->first);
                    else {
                        // A lab mutation nonce must never recreate a retired sibling.
                        auto& retired = portalReceipts.at(it->first).second;
                        retired["ok"] = false;
                        retired["status"] = "retired";
                    }
                    it = ownedJobs.erase(it);
                } else ++it;
            }
        }
        if (newTarget != oldTarget) {
            choice->triggerJob = newTarget;
            runRetiredDestinations[oldTarget] = true;
        }
        choice->zoneJob = newZone;
        choiceNames[objectId] = std::move(replacement);
        auto& receipt = portalReceipts.at(choice->id).second;
        receipt["destination_level"] = newTarget;
        receipt["zone_kind"] = static_cast<int>(newZone.kind);
        receipt["reward_focus"] = static_cast<int>(newZone.reward);
        receipt["zone_affixes"] = ZoneAffixReceipt(newZone.affixes);
        receipt["monster_level"] = newZone.monsterLevel;
        receipt["density"] = newZone.density;
        receipt["magic_find"] = newZone.magicFind;
        if (ticket) {
            receipt["uber_tier"] = newZone.uberTier;
            receipt["uber_class_id"] = newZone.classId;
        }
        receipt["reroll"] = {{"effect", ticket ? "uber_ticket" : RerollEffectName(effect)},
            {"destination_changed", newTarget != oldTarget}, {"item_id", itemId},
            {"status", "native_item_consumed"}};
        choice->result = receipt;
    }
    AbyssTelemetry::recorder.Update([&](auto& r) {
        r.Show(AbyssTelemetry::Reroll, AbyssTelemetry::Describe(newZone, choice->offerIndex),
            static_cast<unsigned>(effect));
    });
    pendingPortalSound.store(RoguelikeLoot::PortalSound(
        ticket ? RoguelikeLoot::RerollEffect::BossZone : effect));
    return true;
}
bool IsRunHostile(UnitAny* defender);
void ScaleRoguelikeDamage(void* game, UnitAny* attacker, UnitAny* defender,
    int bMissile, void* damage) {
    const int level = runStage.load(std::memory_order_acquire);
    if (!game || runGame.load(std::memory_order_acquire) != game || level < 13 ||
        level > 254 || !zoneSlots[level].configured) return;
    ServerMonsters::FlushLateMonsters(game);
    if ((!BossZone(zoneSlots[level].kind) && zoneSlots[level].absoluteDepth <= 99) ||
        !attacker || !defender ||
        !Readable(attacker, sizeof(UnitAny)) || !Readable(defender, sizeof(UnitAny)) ||
        !Readable(defender->pPath, sizeof(Path)) ||
        !Readable(defender->pPath->pRoom1, sizeof(Room1)) ||
        !Readable(defender->pPath->pRoom1->pRoom2, sizeof(Room2)) ||
        !Readable(defender->pPath->pRoom1->pRoom2->pLevel, sizeof(Level)) ||
        defender->pPath->pRoom1->pRoom2->pLevel->dwLevelNo != static_cast<DWORD>(level) ||
        !Readable(damage, 0x2c)) return;
    const bool projectile = bMissile != 0;
    const bool missileUnit = attacker->dwType == UNIT_MISSILE;
    if (projectile) {
        ++runObservedMissileDamage;
        if (!runMissileDamageSample.id)
            runMissileDamageSample = {attacker->dwUnitId, attacker->dwTxtFileNo,
                attacker->dwType, attacker->dwOwnerType, attacker->dwOwnerId};
    } else if (attacker->dwType != UNIT_MONSTER) {
        ++runOtherAttackerDamage;
    }
    if (attacker->dwType != UNIT_MONSTER &&
        !(missileUnit && attacker->dwOwnerType == UNIT_MONSTER)) return;
    const DWORD sourceId = missileUnit ? attacker->dwOwnerId : attacker->dwUnitId;
    const int depth = CombatRunDepth(game, level);
    UnitAny* owner = missileUnit ? FindServerMonster(game, sourceId) : attacker;
    if (!owner || !IsRunHostile(owner)) return;
    WORD nativeLevel = 0;
    const unsigned bossCount = BossZone(zoneSlots[level].kind) ? runBossDamageCount : 0;
    for (unsigned i = 0; i < bossCount; ++i) {
        const BossDamageSource& source = runBossDamageSources[i];
        if (source.id != sourceId) continue;
        // Missile owner fields only nominate a monster. Validate its live
        // server identity, and never scale a recycled GUID or another unit.
        if (owner != source.unit) {
            if (projectile) ++runRejectedMissileOwners;
            return;
        }
        nativeLevel = source.nativeLevel;
        break;
    }
    const auto uber = RoguelikeUber::ForMonster(UberRoot(game, level), owner->dwTxtFileNo);
    if (!nativeLevel && depth <= 99 && !uber.damageBP) return;
    // Physical, fire, lightning, magic, cold, poison rate and burn rate.
    // Duration, drain, stun and other fields are not damage components.
    constexpr size_t components[] = {8, 0x10, 0x1c, 0x20, 0x24, 0x28, 0x14};
    int scaled[std::size(components)];
    auto* bytes = static_cast<BYTE*>(damage);
    for (unsigned i = 0; i < std::size(components); ++i) {
        const int original = *reinterpret_cast<int*>(bytes + components[i]);
        const int64_t value = nativeLevel && original > 0 ?
            (int64_t(original) * zoneSlots[level].configuredRow.wMonLvl[0] +
                nativeLevel / 2) / nativeLevel : original;
        if (value > INT_MAX) return;
        scaled[i] = RoguelikeUber::ScaleHit(static_cast<int>(value), depth, uber);
        if (value > 0 && depth > 99) {
            hitBefore[i] = static_cast<int>(value);
            hitAfter[i] = scaled[i];
        }
    }
    if (nativeLevel && (!runDamageNativeLevel || (projectile && !runDamageMissile)))
        for (unsigned i = 0; i < std::size(components); ++i) {
            const int original = *reinterpret_cast<int*>(bytes + components[i]);
            if (original > 0 && original != scaled[i]) {
                runDamageOriginal = original;
                runDamageApplied = scaled[i];
                runDamageComponent = static_cast<unsigned>(components[i]);
                runDamageNativeLevel = nativeLevel;
                runDamageMissile = projectile;
                break;
            }
        }
    if (nativeLevel && projectile && sourceId == runBossDamageSources[0].id) {
        ++runBossProjectileHits;
        if (!runBossProjectileOriginal)
            for (unsigned i = 0; i < std::size(components); ++i) {
                const int original = *reinterpret_cast<int*>(bytes + components[i]);
                if (original > 0 && original != scaled[i]) {
                    runBossProjectileOriginal = original;
                    runBossProjectileApplied = scaled[i];
                    runBossProjectileComponent = static_cast<unsigned>(components[i]);
                    break;
                }
            }
    }
    for (unsigned i = 0; i < std::size(components); ++i)
        *reinterpret_cast<int*>(bytes + components[i]) = scaled[i];
    if (nativeLevel) {
        ++runScaledHits;
        if (projectile) ++runScaledMissileHits;
    }
}
enum class KillLootClaim { Added, Duplicate, Full };
KillLootClaim ClaimKillLoot(DWORD unitId) {
    constexpr size_t capacity = runKillLootLedger.size();
    constexpr size_t mask = capacity - 1;
    const std::uint64_t key = static_cast<std::uint64_t>(unitId) + 1;
    size_t slot = (static_cast<std::uint64_t>(unitId) * 2654435761u) & mask;
    for (size_t probe = 0; probe < capacity; ++probe) {
        auto& entry = runKillLootLedger[slot];
        if (entry == key) return KillLootClaim::Duplicate;
        if (!entry) { entry = key; return KillLootClaim::Added; }
        slot = (slot + 1) & mask;
    }
    return KillLootClaim::Full;
}
void RollBossEssence(void* game, UnitAny* player, UnitAny* boss, int level, int itemLevel) {
    auto& zone = zoneSlots[level];
    const int actual = static_cast<int>(boss->dwTxtFileNo);
    if (zone.bossRewardsPaid || !RoguelikeBosses::ActBossMinimum(actual) ||
        (actual != zone.selectedClassId && !zone.bossFormation.Extras())) return;
    auto random = RoguelikeEssences::Random(runCharacterName, level, zone.absoluteDepth, actual);
    const unsigned roll = random() % 100;
    // Only the final defeated member rolls an essence.
    const char* code = RoguelikeEssences::BossCode(actual, actual, zone.absoluteDepth, roll);
    zone.bossEssence = {{"boss_id", boss->dwUnitId}, {"class_id", actual}, {"roll", roll}};
    if (!code) return;
    UnitAny* item = nullptr;
    json result = DropRunMisc(game, player, boss, itemLevel, random(), code, nullptr, &item);
    if (result.value("ok", false) && D2COMMON_GetUnitStat(item, STAT_AMMOQUANTITY, 0) != 1) {
        setNativeItemStat(item, STAT_AMMOQUANTITY, 1, 0);
        if (D2COMMON_GetUnitStat(item, STAT_AMMOQUANTITY, 0) != 1) {
            result = Failure("boss essence did not retain quantity one");
            result["cleanup_uncertain"] = !RemoveRolledItem(game, player, item);
        }
    }
    if (!result.value("ok", false)) ReportRunDropFailure(game, player, result);
    zone.bossEssence["code"] = std::string(code, 3);
    zone.bossEssence["result"] = std::move(result);
}
void DropBossReward(void* game, UnitAny* player, UnitAny* boss, int itemLevel, ZoneSlot& zone) {
    // A partially cleared encounter can respawn its primary on resume.
    if (zone.bossRewardsPaid) return;
    zone.bossRewardsPaid = true;
    const int playerLevel = MarketCharacterLevel();
    const unsigned uniqueChance = RoguelikeLoot::DepthReward(
        RoguelikeLoot::BossUniqueChance(RunMagicFind(player)), zone.absoluteDepth,
        RoguelikeLoot::kBasisPoints);
    // Separate from the same kill's Talisman and ordinary loot streams.
    std::minstd_rand random(GetTickCount() ^ (boss->dwUnitId * 2654435761u) ^ 0x63d83595u);
    const unsigned extras = zone.bossFormation.Extras();
    const unsigned count = 2 * extras + std::uniform_int_distribution<unsigned>(
        1, RoguelikeLoot::kBossMaximumRewards)(random);
    for (unsigned i = 0; i < count && runError.empty(); ++i) {
        const DWORD seed = static_cast<DWORD>(random()) ^ 0x9e3779b9u;
        const auto spawn = [&](int quality) {
            return DropRunReward(game, player, itemLevel, playerLevel, quality, false,
                seed, false, boss, RoguelikeLoot::BaseKind::Equipment, 0, true);
        };
        const bool unique = i < extras || EquipmentQualityRoll(seed ^ 0x85ebca6bu) < uniqueChance;
        json result = spawn(unique ? 7 : 6);
        if (unique && result.value("error", "") == "no compiled level-eligible reward base and quality")
            result = spawn(6);
        if (!result.value("ok", false)) ReportRunDropFailure(game, player, result);
        zone.bossRewards.push_back(std::move(result));
    }
    if (!runError.empty()) return;
    if (RollChaseMaterial(random, RoguelikeLoot::kVialOneIn, zone.absoluteDepth))
        DropChaseMaterial(game, player, boss, "lsvl", random());
    if (zone.depth >= RoguelikeLoot::kMirrorBossDepth && runError.empty() &&
        RollChaseMaterial(random, RoguelikeLoot::kMirrorOneIn, zone.absoluteDepth))
        DropChaseMaterial(game, player, boss, "llmr", random());
    if (runError.empty()) {
        const int quantity = std::uniform_int_distribution<int>(
            RoguelikeLoot::kBossShardMinimum, RoguelikeLoot::kBossShardMaximum)(random) * (1 + extras);
        const json shard = DropShardStack(game, player, boss, itemLevel, random(),
            RoguelikeLoot::DepthReward(quantity, zone.absoluteDepth, 36));
        if (!shard.value("ok", false)) ReportRunDropFailure(game, player, shard);
    }
}
// The 0x15 callback is the client-to-server chat receiver, not a sender.
// Transfer the latest server census to the client frame's chat printer.
std::atomic<std::uint64_t> remainingMonstersChat{0};
void FlushRemainingMonstersChat() {
    if (!runGame.load(std::memory_order_acquire) || !IsGameReady()) return;
    std::uint64_t notice = remainingMonstersChat.load(std::memory_order_acquire);
    if (!notice) return;
    const int level = static_cast<int>(notice >> 32);
    if (runStage.load(std::memory_order_acquire) != level) {
        remainingMonstersChat.compare_exchange_strong(
            notice, 0, std::memory_order_acq_rel);
        return;
    }
    if (!PortalArea(D2CLIENT_GetPlayerUnit(), level)) return;
    static const bool clientVerified = [] {
        std::string error;
        return LabProfile::VerifyClient(error);
    }();
    if (!clientVerified) return;
    if (!remainingMonstersChat.compare_exchange_strong(
            notice, 0, std::memory_order_acq_rel)) return;
    const unsigned remaining = static_cast<unsigned>(notice) - 1;
    if (!remaining) return;
    wchar_t text[48];
    if (std::swprintf(text, sizeof(text) / sizeof(text[0]),
            remaining == 1 ? L"%u monster remains" : L"%u monsters remain",
            remaining) > 0)
        D2CLIENT_PrintGameString(text, Grey);
}
bool IsRunHostile(UnitAny* defender) {
    if (PlayerOwnedMonster(defender) ||
        !Readable(defender->pMonsterData, sizeof(*defender->pMonsterData)) ||
        !Readable(defender->pMonsterData->pMonStatsTxt, sizeof(MonStatsTxt))) return false;
    const auto& row = *defender->pMonsterData->pMonStatsTxt;
    return row.dwFlags.bKillable && !row.dwFlags.bNPC && !row.dwFlags.binTown &&
        D2COMMON_GetUnitStat(defender, STAT_ALIGNMENT, 0) == 0;
}
void ReportRemainingMonsters(void* game, int level) {
    if (!runPopulationReady[level]) return;
    unsigned remaining = 0;
    if (ServerMonsters::QueryRoomClear(game, runPlayer, level, &remaining) ==
        ServerMonsters::RoomClearState::Unavailable) return;
    remainingMonstersChat.store((std::uint64_t(level) << 32) |
        (std::uint64_t(remaining) + 1), std::memory_order_release);
}

void RollBossTalisman(void* game, UnitAny* player, const UnitAny* boss, int absoluteDepth) {
    const DWORD seed = GetTickCount() ^ (boss->dwUnitId * 2654435761u);
    std::minstd_rand random(seed ? seed : 1);
    const auto roll = std::uniform_int_distribution<unsigned>(
        0, RoguelikeLoot::kBasisPoints - 1)(random);
    if (!RoguelikeLoot::BossDropsTalisman(roll, absoluteDepth)) return;
    const json talisman = DropRerollConsumable(game, player, MarketCharacterLevel(),
        static_cast<DWORD>(random()), "rrl ");
    if (!talisman.value("ok", false))
        ReportRunDropFailure(game, player, talisman);
}

bool AwardScriptedBossLoot(void* game, UnitAny* player, const ZoneSlot& zone,
    UnitAny* dropper);

bool RecordBossDefeat(void* game, UnitAny* defender, int level) {
    auto& defeats = runBossDefeats[level];
    if (zoneSlots[level].bossFormation.Extras() &&
        defeats.Contains(defender->dwUnitId)) {
        unsigned i = 0;
        while (i < runBossDamageCount && runBossDamageSources[i].id != defender->dwUnitId) ++i;
        if (i == runBossDamageCount || runBossDamageSources[i].unit != defender) return false;
    }
    const unsigned previous = defeats.defeated;
    defeats.Record(defender->dwUnitId);
    auto& sourceZone = zoneSlots[level];
    if (previous != defeats.defeated && !sourceZone.replayCombat && runEncounters[level] == 2) {
        sourceZone.killedHostile = true; // Includes recovered native death sweeps.
        RollUberSource(game, runPlayer, defender, sourceZone,
            RoguelikeUberSources::BossKill(defender->dwTxtFileNo));
        if (!runError.empty()) return false;
    }
    if (previous != defeats.defeated && defeats.Complete(sourceZone.bossFormation) && !sourceZone.replayCombat)
        AbyssTelemetry::Outcome(AbyssTelemetry::BossDefeat);
    runBossKillWitness.store(true, std::memory_order_release);
    auto& zone = zoneSlots[level];
    if (!RoguelikeBosses::DropsScriptedLootOnDeath(zone.selectedClassId) ||
        zone.bossDeathLootPaid || !defeats.Complete()) return true;
    zone.bossDeathLootPaid = AwardScriptedBossLoot(game, runPlayer, zone, defender);
    return zone.bossDeathLootPaid;
}

void AwardRecoveredFinale(void* game, UnitAny* boss, int level) {
    auto& zone = zoneSlots[level];
    if (zone.replayCombat || zone.bossRewardsPaid || !runError.empty()) return;
    const int itemLevel = RoguelikeLoot::RewardItemLevel(
        zone.configuredRow.wMonLvl[0], zone.depth, zone.testOnly);
    RollBossTalisman(game, runPlayer, boss, zone.absoluteDepth);
    if (runError.empty()) RollBossEssence(game, runPlayer, boss, level, itemLevel);
    if (runError.empty()) DropBossReward(game, runPlayer, boss, itemLevel, zone);
}

// Every Tristram death, including a summon, bypasses the kill ledger and
// ordinary/premium rolls. Still record the trio and check for the last add.
bool AllowKillLoot(void* game, UnitAny* defender, int level) {
    if (!BossZone(zoneSlots[level].kind)) return true;
    if (!RecordBossDefeat(game, defender, level)) return false;
    if (!UberTristramArena(level)) return true;
    TryCompleteClear(game, level);
    return false;
}

void OnNaturalKill(void* game, UnitAny* defender) {
    if (runGame.load(std::memory_order_acquire) != game || !game || !runPlayer ||
        !defender || defender->dwType != UNIT_MONSTER ||
        !Readable(defender->pPath, sizeof(Path)) ||
        !Readable(defender->pPath->pRoom1, sizeof(Room1)) ||
        !Readable(defender->pPath->pRoom1->pRoom2, sizeof(Room2)) ||
        !Readable(defender->pPath->pRoom1->pRoom2->pLevel, sizeof(Level)))
        return;
    const int level = runStage.load(std::memory_order_acquire);
    if (level < 13 || level > 254 ||
        defender->pPath->pRoom1->pRoom2->pLevel->dwLevelNo != static_cast<DWORD>(level) ||
        !PortalArea(runPlayer, level) ||
        !ObservationTelemetry::MatchesContext(runEpoch, game, runPlayer))
        return;
    if (zoneSlots[level].kind == Pending::ZoneKind::Malus) {
        RecordMalusKill(defender, level);
        return;
    }
    if (zoneSlots[level].kind == Pending::ZoneKind::TreasureFallen) {
        AwardTreasureFallen(game, runPlayer, defender, level);
        return; // Includes towers: no combat census, kill loot or clear bonus here.
    }
    if (zoneSlots[level].kind == Pending::ZoneKind::EvilUrns) {
        AwardUrnChampionInfusion(game, runPlayer, defender, level);
        return; // This event never gates an exit or participates in full-clear rewards.
    }
    if (runCleared[level] || !IsRunHostile(defender)) return;
    if (level != 20 && (zoneSlots[level].kind == Pending::ZoneKind::Monster ||
        BossZone(zoneSlots[level].kind))) zoneSlots[level].killedHostile = true;
    ReportRemainingMonsters(game, level);
    if (runEncounters[level] == 3 || runEncounters[level] == kEncounterBuilding || !runError.empty()) return;
    if (runEncounters[level] == kEncounterDegraded) {
        TryCompleteClear(game, level);
        return;
    }
    if (ExtraBossCount(zoneSlots[level].affixes) && !runBossUnit[level]) return;
    if (UberArena(level) && !RegisterUberDeath(level, defender)) {
        TryCompleteClear(game, level);
        return;
    }
    if (!AllowKillLoot(game, defender, level)) return;
    const int monsterLevel = level == 20 ? 1 :
        zoneSlots[level].configured ?
            zoneSlots[level].configuredRow.wMonLvl[0] : 0;
    const int itemLevel = RoguelikeLoot::RewardItemLevel(monsterLevel,
        zoneSlots[level].depth, zoneSlots[level].testOnly);
    if (itemLevel < 1 || itemLevel > 99) {
        ++runDropFailureCount;
        runDropError = "monster loot has no valid zone item level";
        TryCompleteClear(game, level);
        return;
    }
    if (runKillLootLedgerLevel != level) {
        runKillLootLedger.fill(0);
        runKillLootLedgerLevel = level;
    }
    const KillLootClaim claim = ClaimKillLoot(defender->dwUnitId);
    if (claim == KillLootClaim::Full) {
        ++runDropFailureCount;
        runDropError = "per-zone monster loot deduplication ledger is full";
        TryCompleteClear(game, level);
        return;
    }
    if (claim == KillLootClaim::Duplicate) {
        TryCompleteClear(game, level);
        return;
    }
    if (level == 20 && runRootLevel == 20) {
        sgptDataTable* table = Tables();
        if (!table || !table->pLevelsTxt || table->dwLevelsRecs <= 20 ||
            defender->dwTxtFileNo != table->pLevelsTxt[20].wMon[0]) {
            runError = "starter zombie identity changed at death";
            return;
        }
        TryCompleteClear(game, level, defender);
        return;
    }
    if (BossZone(zoneSlots[level].kind) && !runBossUnit[level]) {
        runError = "boss zone primary identity is unavailable";
        return;
    }
    if (zoneSlots[level].replayCombat) {
        TryCompleteClear(game, level);
        return;
    }
    auto& combat = zoneSlots[level];
    if (combat.kind == Pending::ZoneKind::Monster && combat.sourceInvaders.count) {
        const auto reward = combat.sourceInvaders.Claim(defender->dwUnitId, defender->dwTxtFileNo);
        if (reward.code) RollUberSource(game, runPlayer, defender, combat, reward);
        if (!runError.empty()) return;
    }
    // Defer the one premium roll to the last witnessed member, in either kill order.
    const auto& defeats = runBossDefeats[level];
    const auto formation = zoneSlots[level].bossFormation;
    const bool designatedBoss = !formation.Extras() ?
        DesignatedBossDrop(level, defender) : !zoneSlots[level].bossRewardsPaid &&
            defeats.Contains(defender->dwUnitId) && defeats.Complete(formation);
    if (BossZone(zoneSlots[level].kind) && designatedBoss)
        RollBossTalisman(game, runPlayer, defender, zoneSlots[level].absoluteDepth);
    if (!runError.empty()) return;
    DropMonsterLoot(game, runPlayer, defender, itemLevel, level, designatedBoss);
    if (!runError.empty()) return;
    if (BossZone(zoneSlots[level].kind) && designatedBoss) {
        RollBossEssence(game, runPlayer, defender, level, itemLevel);
        if (!runError.empty()) return;
        DropBossReward(game, runPlayer, defender, itemLevel, zoneSlots[level]);
    }
    if (!runError.empty()) return;
    TryCompleteClear(game, level);
}
bool AwardFocusedClearLoot(void* game, UnitAny* player, int level) {
    const ZoneSlot& zone = zoneSlots[level];
    if (!zone.configured || runClearRewardIds[level][0]) return false;
    const int playerLevel = MarketCharacterLevel();
    const int itemLevel = RoguelikeLoot::RewardItemLevel(
        zone.configuredRow.wMonLvl[0], zone.depth, zone.testOnly);
    const DWORD seed = GetTickCount() ^ (level * 2654435761u);
    std::minstd_rand random(seed ? seed : 1);
    std::minstd_rand* combatRandom = BossZone(zone.kind) ? nullptr : &random;
    const auto focus = zone.reward;
    const unsigned rewardBonusBP = MapRewardBonusBP(level, false);
    if (!RollFocusedReward(focus, player, random, rewardBonusBP, zone.absoluteDepth)) return true;
    const auto primary = RoguelikeLoot::PlanMonsterDrops(focus, 1).primary.kind;
    if (RoguelikeLoot::IsFocusedGearDrop(primary) &&
        !RoguelikeLoot::KeepFocusedGearRoll(random(), primary, 0, zone.absoluteDepth)) return true;
    const json first = DropMonsterItem(game, player, nullptr, itemLevel,
        playerLevel, zone, primary, random(), 0, combatRandom, rewardBonusBP);
    if (first.contains("item_id"))
        runClearRewardIds[level][0] = first["item_id"].get<DWORD>();
    else if (!first.value("omitted", false)) {
        ReportRunDropFailure(game, player, first);
        if (!runError.empty()) return false;
    }
    if (focus != Pending::RewardFocus::Socketables ||
        !RoguelikeLoot::KeepFocusedGearRoll(random(), primary, 0, zone.absoluteDepth)) return true;
    const json second = DropRunSocketable(game, player, nullptr, itemLevel,
        playerLevel, zone.absoluteDepth, static_cast<unsigned>(seed % 3u),
        seed ^ 0x9e3779b9u, combatRandom);
    if (second.value("omitted", false)) return true;
    if (second.value("ok", false))
        runClearRewardIds[level][1] = second["item_id"].get<DWORD>();
    else {
        ReportRunDropFailure(game, player, second);
        if (!runError.empty()) return false;
    }
    return true;
}
bool AwardLucionAmulet(void* game, UnitAny* player, UnitAny* dropper,
    int itemLevel, DWORD seed, int absoluteDepth) {
    std::minstd_rand random(seed ^ 0x63d83595u);
    constexpr unsigned pool = RoguelikeBosses::kLucionAmuletRolls / 4;
    const unsigned ticket = std::uniform_int_distribution<unsigned>(
        0, RoguelikeBosses::kLucionAmuletRolls * 100 - 1)(random);
    const char* unique = ticket < RoguelikeLoot::DepthReward(pool * 100, absoluteDepth,
        RoguelikeBosses::kLucionAmuletRolls * 100) ?
        RoguelikeBosses::LucionUniqueAmulet(ticket % pool, itemLevel) : nullptr;
    UnitAny* amulet = nullptr;
    json result = DropRunMisc(game, player, dropper, itemLevel, seed,
        "amu ", unique, &amulet, 6, true);
    if (result.value("ok", false)) {
        std::string error;
        WssCorruptionSelection first{};
        if (ApplyWssCorruption(game, amulet, seed, first, error) &&
            ApplyAmuletDesecration(game, amulet, seed ^ 0x9e3779b9u,
                first.output.marker, error))
            return true;
        result = Failure(error);
        result["cleanup_uncertain"] = !RemoveRolledItem(game, player, amulet);
    }
    ReportRunDropFailure(game, player, result);
    if (runError.empty()) runError = runDropError;
    return false;
}
bool AwardExclusiveBossLoot(void* game, UnitAny* player, int classId, DWORD seed, int absoluteDepth) {
    const unsigned tickets = RoguelikeBosses::ExclusiveTicketCount(classId);
    if (!tickets) return true;
    std::minstd_rand random(seed ^ 0xbc37a1d5u);
    const unsigned pool = RoguelikeBosses::ExclusivePoolSize(classId);
    const unsigned ticket = std::uniform_int_distribution<unsigned>(0, tickets * 100 - 1)(random);
    if (ticket >= RoguelikeLoot::DepthReward(pool * 100, absoluteDepth, tickets * 100)) return true;
    const auto reward = RoguelikeBosses::ExclusiveReward(classId, ticket % pool);
    const json item = DropRunExact(game, player, nullptr, RoguelikeBosses::kExclusiveLevel,
        static_cast<DWORD>(random()), reward.code, reward.unique, false);
    if (!item.value("ok", false)) ReportRunDropFailure(game, player, item);
    return runError.empty();
}
bool AwardScriptedBossLoot(void* game, UnitAny* player, const ZoneSlot& zone,
    UnitAny* dropper) {
    if (zone.selectedClassId == RoguelikeBosses::kLucion)
        return AwardLucionAmulet(game, player, dropper,
            (std::max)(zone.depth, static_cast<int>(zone.configuredRow.wMonLvl[0])),
            GetTickCount() ^ player->dwUnitId, zone.absoluteDepth);
    const auto rewards = RoguelikeBosses::ScriptedRewards(zone.selectedClassId);
    if (!rewards[0].code) return true;
    const int itemLevel = zone.configuredRow.wMonLvl[0];
    std::array<UnitAny*, std::tuple_size_v<decltype(rewards)>> created{};
    const DWORD seed = GetTickCount() ^ player->dwUnitId;
    for (std::size_t i = 0; i < rewards.size() && rewards[i].code; ++i) {
        const auto& reward = rewards[i];
        const json item = DropRunMisc(game, player, dropper, itemLevel,
            seed + static_cast<DWORD>(i), reward.code, reward.unique, &created[i]);
        if (item.value("ok", false)) continue;
        bool recovered = !item.value("cleanup_uncertain", false);
        for (std::size_t j = 0; j < i; ++j)
            if (!RemoveRolledItem(game, player, created[j])) recovered = false;
        runError = recovered ? item.value("error", std::string("native boss loot failed")) :
            "native boss loot cleanup could not be verified";
        ReportRunDropFailure(game, player, item);
        return false;
    }
    // The bonus is independent of the guaranteed trophy and never replaces it.
    return AwardExclusiveBossLoot(game, player, zone.selectedClassId, seed, zone.absoluteDepth);
}
// Pay the one-Zombie introduction once, on the certified clear. A later
// settlement has no safe corpse pointer; ground drops then use the player.
bool AwardStarterLoot(void* game, UnitAny* zombie) {
    const DWORD seed = (zombie ? zombie : runPlayer)->dwUnitId ^ GetTickCount();
    const json tome = DropTome(game, runPlayer, zombie, 1, seed);
    if (!tome.value("ok", false)) {
        ReportRunDropFailure(game, runPlayer, tome);
        runError = runDropError;
        return false;
    }
    constexpr struct { const char* code; int gold; } drops[] = {
        {"box ", 0}, {"rid ", 0}, {"gld ", 2500}};
    for (unsigned i = 0; i < std::size(drops); ++i) {
        const json reward = DropRunMisc(game, runPlayer, zombie,
            1, seed ^ (0x9e3779b9u * (i + 1)), drops[i].code,
            nullptr, nullptr, 2, false, drops[i].gold);
        if (reward.value("ok", false)) continue;
        ReportRunDropFailure(game, runPlayer, reward);
        runError = runDropError;
        return false;
    }
    return true;
}
void TryCompleteClear(void* game, int level, UnitAny* starter) {
    if (!runError.empty() || runCleared[level]) return;
    const bool degraded = runEncounters[level] == kEncounterDegraded;
    if (degraded && runResume.active) return;
    if (BossZone(zoneSlots[level].kind) &&
        (!degraded || zoneSlots[level].bossFormation.Extras()) &&
        !runBossDefeats[level].Complete(zoneSlots[level].bossFormation)) return;
    const bool pack = level == 20 || zoneSlots[level].kind == Pending::ZoneKind::Monster;
    if (pack && !degraded && (!runPopulationReady[level] ||
        (runEncounters[level] != 1 && runEncounters[level] != 2))) return;
    const auto clear = ServerMonsters::QueryRoomClear(game, runPlayer, level);
    runClearRetry.store(clear == ServerMonsters::RoomClearState::Unavailable ||
        ((degraded || pack) && clear == ServerMonsters::RoomClearState::LivingHostiles),
        std::memory_order_release);
    if (clear != ServerMonsters::RoomClearState::Clear) return;
    remainingMonstersChat.store(0, std::memory_order_release);
    if (!degraded && level == 20 && runRootLevel == 20 && !AwardStarterLoot(game, starter)) return;
    if (level != 20 && !UberTristramArena(level) &&
        !AwardFocusedClearLoot(game, runPlayer, level)) return;
    if (!degraded && BossZone(zoneSlots[level].kind) &&
        !RoguelikeBosses::DropsScriptedLootOnDeath(zoneSlots[level].selectedClassId) &&
        !AwardScriptedBossLoot(game, runPlayer, zoneSlots[level], nullptr)) return;
    runCleared[level] = true;
    // A resumed partial fight can still earn its first certified clear.
    if (!degraded) AbyssTelemetry::Outcome(AbyssTelemetry::Clear);
    runBossKillWitness.store(false, std::memory_order_release);
    runClearRetry.store(false, std::memory_order_release);
    // A resumed unfinished fight still earns the first certified clear, never replayed kills.
    if (!degraded && level != 20) RollUberClearSources(game, runPlayer, zoneSlots[level]);
    if (!runError.empty()) return;
    // A level award may already have mutated XP. Don't replay it or strand
    // a certified clear if its read-back fails.
    if (!CharacterState::AwardClearLevel(game, runPlayer))
        runDropError = "native clear level award did not verify";
    if (!AwardMercClearLevel(game, runPlayer))
        OutputDebugStringA("Roguelike: mercenary clear level award did not verify.\n");
    if (!zoneSlots[level].testOnly)
        OfferChoices(game, level);
}
void RequestRunAuraPulse() {
    if (!runGame.load(std::memory_order_acquire)) return;
    const RunAuraCastState castState =
        runAuraCastState.load(std::memory_order_acquire);
    if (castState == RunAuraCastState::Idle &&
        !runAuraPending.load(std::memory_order_acquire))
        return;
    if (castState == RunAuraCastState::Send) {
        const WORD skill = runAuraCastSkill.load(std::memory_order_relaxed);
        const DWORD targetId = runAuraCastTarget.load(std::memory_order_relaxed);
        const DWORD targetType =
            runAuraCastTargetType.load(std::memory_order_relaxed);
        BYTE select[9] = {0x3C, static_cast<BYTE>(skill),
            static_cast<BYTE>(skill >> 8), 0, 0, 0xFF, 0xFF, 0xFF, 0xFF};
        BYTE use[9] = {0x0D};
        memcpy(use + 1, &targetType, sizeof(targetType));
        memcpy(use + 5, &targetId, sizeof(targetId));
        const bool sent = D2NET_SendPacket(sizeof(select), 0, select) != 0 &&
            D2NET_SendPacket(sizeof(use), 0, use) != 0;
        runAuraCastState.store(sent ? RunAuraCastState::Sent :
            RunAuraCastState::Failed, std::memory_order_release);
    }
    static DWORD nextAttempt = 0;
    const DWORD now = GetTickCount();
    if (static_cast<LONG>(now - nextAttempt) < 0) return;
    nextAttempt = now + 100;
    BYTE packet[16] = {0x15, 1, 0};
    memcpy(packet + 3, "run aura", sizeof("run aura") - 1);
    D2NET_SendPacket(sizeof(packet), 0, packet);
}
bool HasEquippedDepthEffect(Inventory* inventory) {
    for (int slot = EQUIP_HEAD; slot <= EQUIP_LEFT_SECONDARY; ++slot) {
        if (!(RoguelikeDepthMagic::kEquipmentSlots & (1u << slot))) continue;
        UnitAny* item = D2COMMON_GetItemByBodyLoc(inventory, slot);
        if (!Readable(item, sizeof(UnitAny)) || item->dwType != UNIT_ITEM ||
            !Readable(item->pItemData, sizeof(ItemData))) continue;
        for (const auto& effect : RoguelikeDepthMagic::kEffects)
            if ((effect.equipmentSlots & (1u << slot)) &&
                RoguelikeDepthMagic::Matches(
                    effect, item->pItemData->wPrefix, item->pItemData->wSuffix))
                return true;
    }
    return false;
}
bool HasCarriedDepthEffect(Inventory* inventory) {
    unsigned visited = 0;
    for (UnitAny* item = D2COMMON_GetItemFromInventory(inventory);
         item && ++visited <= 4096;
         item = D2COMMON_GetNextItemFromInventory(item)) {
        if (!Readable(item, sizeof(UnitAny)) || item->dwType != UNIT_ITEM ||
            !Readable(item->pItemData, sizeof(ItemData)) ||
            item->pItemData->pOwnerInventory != inventory) break;
        const ItemsTxt* text = nullptr;
        if (!ValidCarriedDepthCharm(item, inventory, inventory->pOwner, text))
            continue;
        const ItemData* data = item->pItemData;
        const bool bankedTome = IsBankedTomeItem(data, text);
        if (bankedTome) {
            for (unsigned stat : RoguelikeDepthMagic::kTomeBankIds)
                if (RoguelikeDepthMagic::BankMask(stat,
                        D2COMMON_GetUnitStat(item, stat, 0))) return true;
        // This only schedules a refresh for a legacy charm carrying its
        // original MF/XP bits; it does not map those bits to registry entries.
        } else if (RoguelikeDepthMagic::LegacyCharmCode(text->szCode) &&
            RoguelikeDepthMagic::LegacyCharmMask(D2COMMON_GetUnitStat(
                item, RoguelikeDepthMagic::kLegacyCharmStatId, 0))) {
            return true;
        }
    }
    return false;
}
// S14 omits some zone stats from client packets. Reconcile the list itself,
// not player totals: gear, shrines and skill states must remain additive.
void SyncClientDepthSheet(UnitAny* player, const DepthSnapshot& snapshot) {
    static UnitAny* owner = nullptr;
    static StatList* owned = nullptr;
    static const Stat* entries = nullptr;
    static SheetValues applied{};
    if (owner != player) {
        owner = player;
        owned = nullptr; // Native player teardown owns the old list.
    }
    if (!player || !player->pStats || (!snapshot.depth && !owned)) return;
    SheetValues target{};
    if (snapshot.depth && snapshot.playerId == player->dwUnitId &&
        player->dwMode != PLAYER_MODE_DEATH && player->dwMode != PLAYER_MODE_DEAD &&
        PortalArea(player, snapshot.area)) {
        const auto received = ReadZoneSheet(player);
        for (size_t i = 0; i < target.size(); ++i)
            target[i] = snapshot.sheet[i] - received[i];
    }
    if (owned) {
        // pNext is the extended list's active tail on S14. Never dereference
        // a cached list after native removal or assume it survived a refresh.
        StatList* list = player->pStats->pNext;
        while (list && list != owned) list = list->pPrevLink;
        // The native pool can recycle the same list address for another state.
        if (!list || list->pStat != entries || list->dwUnitType != player->dwType ||
            list->dwUnitId != player->dwUnitId || list == D2COMMON_GetStateStatList(player, 0xc6))
            owned = nullptr;
    }
    if (target == (owned ? applied : SheetValues{})) return;
    const auto* module = reinterpret_cast<const BYTE*>(GetModuleHandleA("ProjectDiablo.dll"));
    if (!ProjectDiabloImportThunk(module, 0x30c540, 0x5eaa1c, 0x4a8b9c)) return;
    if (owned) {
        FreePropertyList(owned, module);
        owned = nullptr;
    }
    if (target == SheetValues{}) return;
    StatList* list = D2COMMON_AllocatePropertyList(nullptr, 0, 0,
        player->dwType, player->dwUnitId);
    if (!list) return;
    for (size_t i = 0; i < target.size(); ++i) {
        if (target[i] && !D2COMMON_SetPropertyStat(list, kSheetStats[i], target[i], 0)) {
            FreePropertyList(list, module);
            return;
        }
    }
    D2COMMON_AttachPropertyList(player, list, TRUE);
    owned = list;
    entries = list->pStat;
    applied = target;
}
void RequestDepthMagicPulse() {
    if (!runGame.load(std::memory_order_acquire)) return;
    // Obtain the initial verified depth even without a depth affix. Once
    // published, keep stat pulses gated by owned effects as before.
    const int area = runStage.load(std::memory_order_acquire);
    if (area != 20 && (area < 13 || area > 254)) return;
    // A native town/area change can precede the next server pulse. Only
    // the verified server callback can publish a new nonzero snapshot.
    if (ServerSpawns::TooltipRunDepth() &&
        !PortalArea(D2CLIENT_GetPlayerUnit(), area))
        depthSnapshot.store({}, std::memory_order_release);
    static DWORD nextAttempt = 0;
    const DWORD now = GetTickCount();
    if (static_cast<LONG>(now - nextAttempt) < 0) return;
    nextAttempt = now + 200;
    if (!depthMagicActive.load(std::memory_order_acquire) &&
        ServerSpawns::TooltipRunDepth()) {
        UnitAny* player = D2CLIENT_GetPlayerUnit();
        if (!Readable(player, sizeof(UnitAny)) ||
            !Readable(player->pInventory, sizeof(Inventory)) ||
            player->pInventory->pOwner != player) return;
        Inventory* inventory = player->pInventory;
        if (!HasEquippedDepthEffect(inventory) && !HasCarriedDepthEffect(inventory))
            return;
    }
    BYTE packet[16] = {0x15, 1, 0};
    memcpy(packet + 3, "run depth", sizeof("run depth") - 1);
    D2NET_SendPacket(sizeof(packet), 0, packet);
}
void QueueAutomaticEntrance() {
    static DWORD nextAttempt = 0; // The server's Queued->Handled CAS is the acknowledgement.
    const DWORD now = GetTickCount();
    if (static_cast<LONG>(now - nextAttempt) < 0) return;
    auto expected = AutoEntrance::Waiting;
    if (!autoEntrance.compare_exchange_strong(expected, AutoEntrance::Queued) &&
        expected != AutoEntrance::Queued) return;
    nextAttempt = now + 500;
    // Native chat framing: command NUL, recipient NUL, extension length zero.
    BYTE packet[5 + sizeof(kAutoEntranceCommand)] = {0x15, 1, 0};
    memcpy(packet + 3, kAutoEntranceCommand, sizeof(kAutoEntranceCommand) - 1);
    if (!D2NET_SendPacket(sizeof(packet), 0, packet) &&
        expected == AutoEntrance::Waiting) {
        expected = AutoEntrance::Queued;
        autoEntrance.compare_exchange_strong(expected, AutoEntrance::Waiting);
    }
}
void RequestAutomaticEntrance() {
    if (autoEntrance.load(std::memory_order_acquire) == AutoEntrance::Handled ||
        !hookPairReady.load(std::memory_order_acquire) || !IsGameReady()) return;
    UnitAny* player = D2CLIENT_GetPlayerUnit();
    if (!PortalArea(player, 1) || player->dwMode == PLAYER_MODE_DEATH ||
        player->dwMode == PLAYER_MODE_DEAD) return;
    const auto* client = reinterpret_cast<const BYTE*>(GetModuleHandleA("D2Client.dll"));
    if (!client) return;
    // Pinned 1.13c client startup: check the absolute mode load and its zero branch.
    const BYTE tail[] = {0x33,0xff,0x3b,0xc3,0x75,0x17};
    const BYTE* site = client + 0x44cee;
    const auto* mode = reinterpret_cast<const DWORD*>(client + 0x11c394);
    DWORD operand = 0;
    if (!Readable(site, 5 + sizeof(tail)) || !Readable(mode, sizeof(*mode))) return;
    memcpy(&operand, site + 1, sizeof(operand));
    constexpr wchar_t starterName[] = L"The Abyss - Level 1";
    const wchar_t* title = D2CLIENT_GetLevelName(20);
    const bool eligible = site[0] == 0xa1 && operand == reinterpret_cast<DWORD>(mode) &&
        !memcmp(site + 5, tail, sizeof(tail)) && *mode == 0 &&
        Readable(title, sizeof(starterName)) && !memcmp(title, starterName, sizeof(starterName));
    // A live town player may precede client title/mode readiness. Do not
    // consume the one-shot request until its pinned client checks pass.
    if (!eligible) return;
    QueueAutomaticEntrance();
}
bool PlayRunSound(UnitAny* player, int sound) {
    using PlaySound = BOOL (__stdcall*)(UnitAny*, int, int, int, BOOL);
    static const auto play = reinterpret_cast<PlaySound>(GetProcAddress(
        GetModuleHandleA("ProjectDiablo.dll"), "_D2Client_PlaySoundWithCustomVolumeOrPriority@20"));
    return player && play && play(player, sound, 255, 255, FALSE);
}
void PlayAbyssEntryVoice() {
    int pending = kAbyssVoicePending;
    if (abyssEntryVoice.load(std::memory_order_acquire) != pending || runResume.active)
        return;
    const int area = runStage.load(std::memory_order_acquire);
    UnitAny* player = D2CLIENT_GetPlayerUnit();
    if (area < 13 || !PortalArea(player, area)) return;
    // S14 Sounds.txt *_act1_find_den rows, in native character class order.
    constexpr int voices[] = {2969, 3281, 3125, 3203, 3047, 3437, 3359};
    if (!abyssEntryVoice.compare_exchange_strong(pending, kAbyssVoiceAttempted) ||
        player->dwTxtFileNo >= std::size(voices)) return;
    const int sound = voices[player->dwTxtFileNo];
    if (PlayRunSound(player, sound)) {
        int attempted = kAbyssVoiceAttempted;
        abyssEntryVoice.compare_exchange_strong(attempted, sound);
    }
}
void RequestServerSettlement() {
    static DWORD nextAttempt = 0;
    const DWORD now = GetTickCount();
    if (static_cast<LONG>(now - nextAttempt) < 0) return;
    nextAttempt = now + 500;
    BYTE packet[16] = {0x15, 1, 0};
    memcpy(packet + 3, "run settle", 10);
    D2NET_SendPacket(sizeof(packet), 0, packet);
}
bool BuffTimersEnabled(const std::string& directory) {
    static ULONGLONG nextCheck = 0;
    static FILETIME lastWrite{};
    static bool enabled = false;
    const auto now = GetTickCount64();
    if (now < nextCheck) return enabled;
    nextCheck = now + 1000;
    const std::string path = directory + "ProjectDiablo.json";
    WIN32_FILE_ATTRIBUTE_DATA attr{};
    if (!GetFileAttributesExA(path.c_str(), GetFileExInfoStandard, &attr) ||
        attr.nFileSizeHigh || attr.nFileSizeLow > 1024 * 1024) return false;
    if (!CompareFileTime(&lastWrite, &attr.ftLastWriteTime)) return enabled;
    std::ifstream file(path);
    if (!file) return false;
    const auto settings = json::parse(file, nullptr, false);
    if (!settings.is_object()) return false;
    lastWrite = attr.ftLastWriteTime;
    const auto group = settings.find("pd2_game_settings");
    enabled = group != settings.end() && group->is_object() &&
        group->contains("buff_timers") && group->at("buff_timers") == true;
    return enabled;
}
void DrawBuffTimers(const std::string& directory) {
    if (!runGame.load() || !D2GFX_DrawRectangle || D2CLIENT_GetUIState(UI_HELP_MENU)) return;
    UnitAny* player = D2CLIENT_GetPlayerUnit();
    if (!player || player->dwMode == PLAYER_MODE_DEAD || player->dwMode == PLAYER_MODE_DEATH) return;
    static ULONGLONG nextSample = 0;
    const auto now = GetTickCount64();
    if (now >= nextSample) {
        nextSample = now + 250;
        const bool active = std::any_of(std::begin(timedBuffs), std::end(timedBuffs),
            [player](const TimedBuff& buff) { return D2COMMON_GetUnitState(player, buff.state) != 0; });
        showBuffTimers.store(active && BuffTimersEnabled(directory));
        if (showBuffTimers.load()) {
            BYTE packet[16] = {0x15, 1, 0};
            memcpy(packet + 3, "run timers", sizeof("run timers") - 1);
            D2NET_SendPacket(sizeof(packet), 0, packet);
        }
    }
    if (!showBuffTimers.load()) return;
    BuffSnapshot current;
    {
        std::lock_guard<std::mutex> guard(buffMutex);
        current = buffSnapshot;
    }
    if (current.playerId != player->dwUnitId) return;
    int shown = 0;
    DWORD font = 0;
    for (size_t i = 0; i < current.seconds.size(); ++i) {
        const unsigned seconds = current.seconds[i];
        if (!seconds || !D2COMMON_GetUnitState(player, timedBuffs[i].state)) continue;
        if (!shown) font = D2WIN_SetTextSize(6);
        const int x = 119 + (shown % 4) * 32;
        const int y = int(*p_D2CLIENT_ScreenSizeY) - 63 - (shown / 4) * 30;
        D2GFX_DrawRectangle(x, y - 26, x + 30, y, 0, 2);
        wchar_t text[16];
        if (seconds >= 600) swprintf_s(text, L"%um", (seconds + 59) / 60);
        else swprintf_s(text, L"%us", seconds);
        D2WIN_DrawText(timedBuffs[i].label, x + 4, y - 14, 4, 0);
        D2WIN_DrawText(text, x + 4, y - 3, seconds <= 5 ? 1 : 0, 0);
        ++shown;
    }
    if (shown) D2WIN_SetTextSize(font);
}
void DrawMonsterDot(int x, int y);
void DrawMonsterDots() {
    const int level = runStage.load();
    if (level < 13 || level > 254 || !runGame.load() || !MonsterDotsEnabled().load() ||
        !PortalArea(D2CLIENT_GetPlayerUnit(), level)) return;
    static ULONGLONG nextSample = 0;
    const auto now = GetTickCount64();
    if (now >= nextSample) {
        nextSample = now + 250;
        BYTE packet[13] = {0x15, 1, 0};
        memcpy(packet + 3, "run map", 7);
        D2NET_SendPacket(sizeof(packet), 0, packet);
    }
    static std::array<POINT, 1024> points;
    unsigned count;
    {
        std::lock_guard<std::mutex> guard(monsterDots.mutex);
        if (monsterDots.level != level || now > monsterDots.sampled + 750) return;
        count = monsterDots.count;
        std::copy_n(monsterDots.points.begin(), count, points.begin());
    }
    for (unsigned i = 0; i < count; ++i)
        DrawMonsterDot(points[i].x, points[i].y);
}
void SettleRunFrame() {
    RequestAutomaticEntrance();
    PlayAbyssEntryVoice();
    if (const int sound = pendingPortalSound.exchange(0))
        lastPortalSound.store(PlayRunSound(D2CLIENT_GetPlayerUnit(), sound) ? sound : -1);
    RequestDepthMagicPulse();
    HandleRunDeath();
    SyncClientDepthSheet(IsGameReady() ? D2CLIENT_GetPlayerUnit() : nullptr,
        depthSnapshot.load(std::memory_order_acquire));
    FlushRemainingMonstersChat();
    RequestRunAuraPulse();
    const int level = runStage.load(std::memory_order_acquire);
    UpdateArenaPalette(level);
    if (runResume.active) {
        RequestServerSettlement();
        return;
    }
    void* game = runGame.load(std::memory_order_acquire);
    UnitAny* player = runPlayer;
    if (game && player && level >= 13 && level <= 254 && level != 20 &&
        zoneSlots[level].configured && !runPopulationReady[level] &&
        runError.empty() && PortalArea(player, level)) {
        RequestServerSettlement();
        return;
    }
    const bool chestPending = level >= 13 && level <= 254 &&
        zoneSlots[level].configured &&
        runError.empty() &&
        ((zoneSlots[level].kind == Pending::ZoneKind::Chest &&
          std::find(runChestSettled[level].begin(), runChestSettled[level].end(), false) !=
              runChestSettled[level].end()) ||
         (zoneSlots[level].kind == Pending::ZoneKind::Shrine &&
          !runChestSettled[level][0]));
    const bool placementPending = runChoicePlacementPending.load(std::memory_order_acquire);
    const bool clearPending = runClearRetry.load(std::memory_order_acquire);
    if (!game || level < 13 || level > 254 || !PortalArea(player, level)) return;
    const bool starterPending = level == 20 &&
        !runStarterSettled.load(std::memory_order_acquire);
    if (!ServerMonsters::LateMonstersPending() &&
        !placementPending && !clearPending && !starterPending && !chestPending &&
        fallenPulseLevel.load(std::memory_order_acquire) != level &&
        !runBossKillWitness.load(std::memory_order_acquire)) return;
    // Empty starter population, witnessed clears, and safe placement retries
    // can require a later server frame.
    RequestServerSettlement();
}
// Softcore restarts reuse this game and its cached regions; normal exits do not.
void RestoreDeathRegions(void* game) {
    if (!game || game != zoneGame || zoneEpoch != runEpoch || !Readable(game, 0x26f2)) return;
    // The game survives death. Retire the three counted lists together before
    // ResetZoneRows forgets their owner; never clear a changed PD2 context.
    const LiveMapContext live{static_cast<BYTE*>(game)};
    if (live.OwnedByRun(runEpoch))
        *live.monsterCount = *live.playerCount = *live.globalCount = 0;
    auto* regions = reinterpret_cast<BYTE* const*>(static_cast<BYTE*>(game) + 0xF0);
    for (int level = 13; level <= 254; ++level) {
        const auto& slot = zoneSlots[level];
        if (!slot.configured || !Readable(regions + level, sizeof(void*))) continue;
        BYTE* region = regions[level];
        if (!Readable(region, 0x2E4) ||
            *reinterpret_cast<DWORD*>(region + 0x2C0) != static_cast<DWORD>(level) ||
            *reinterpret_cast<DWORD*>(region + 0x2B8) != slot.regionDensity) continue;
        *reinterpret_cast<DWORD*>(region + 0x2B8) = slot.original.dwMonDen[0];
        *reinterpret_cast<int*>(region + 0x2dc) = slot.originalRegionLevel;
        *reinterpret_cast<int*>(region + 0x2e0) = slot.originalRegionBaseLevel;
    }
}
void ResetAreaUsage(bool leavingGame) {
    if (leavingGame) {
        runAreaUsageGame = nullptr;
        runAreaUsageEpoch.clear();
        runUsedAreas.fill(false);
        return;
    }
    // Unloaded rooms can still contain inactive monsters. A death is not
    // retirement: keep uncleaned arenas unavailable for this game.
    for (size_t level = 0; level < runUsedAreas.size(); ++level)
        if (level == 20 || zoneSlots[level].reusable) runUsedAreas[level] = false;
}
void RestoreRoguelikeZones(bool saveSnapshot) {
    RoguelikeImbuePanel::Invalidate();
    showBuffTimers.store(false);
    {
        std::lock_guard<std::mutex> guard(monsterDots.mutex);
        monsterDots.count = 0;
    }
    {
        std::lock_guard<std::mutex> guard(buffMutex);
        buffSnapshot = {};
    }
    void* previousGame = runGame.load(std::memory_order_acquire);
    UnitAny* previousPlayer = runPlayer;
    if (!saveSnapshot) RestoreDeathRegions(previousGame);
    if (!ClearRunAuraSkill(previousGame, previousPlayer)) {
        OutputDebugStringA("Roguelike game teardown could not verify temporary aura skill cleanup\n");
        // Keep the static Skill storage quarantined; UseAuraItem rejects reuse while it may still be linked to the old player.
    }
    json snapshotStatus = {{"attempted", false},
        {"root_destination", runRouteNext[1]},
        {"active_level", runStage.load(std::memory_order_acquire)},
        {"route_edge_count", 0}};
    snapshotStatus["run_serial"] = runActiveSerial;
    int routeEdgeCount = 0;
    for (int from = 1; from < 255; ++from)
        if (runRouteNext[from] >= 0) ++routeEdgeCount;
    snapshotStatus["route_edge_count"] = routeEdgeCount;
    snapshotStatus["natural_drop_failures"] = runDropFailureCount;
    snapshotStatus["last_natural_drop_error"] = runDropError;
    if (saveSnapshot) AbyssTelemetry::Outcome(AbyssTelemetry::Exit);
    if (!saveSnapshot) {
        snapshotStatus["reason"] = "softcore_death_reset";
    } else if (runResume.active) {
        snapshotStatus["reason"] = "resume_in_progress; existing snapshot preserved";
    } else if (!previousGame || !previousPlayer || runEpoch.empty()) {
        snapshotStatus["reason"] = "no_active_run_context";
    } else if (runRouteNext[1] != runRootLevel ||
        (runRootLevel != 20 && !IsRunArenaLevel(runRootLevel))) {
        snapshotStatus["reason"] = "town-to-run-root route missing";
    } else {
        snapshotStatus["attempted"] = true;
        std::string saveError;
        const bool saved = SaveRunSnapshot(previousGame, previousPlayer, saveError);
        snapshotStatus["saved"] = saved;
        if (!saved) snapshotStatus["error"] = saveError;
        if (!saved)
            OutputDebugStringA(("Roguelike route snapshot not saved: " +
                saveError + "\n").c_str());
    }
    {
        std::lock_guard<std::mutex> lock(mutex);
        lastRunSnapshotStatus = std::move(snapshotStatus);
    }
    depthSnapshot.store({}, std::memory_order_release);
    essenceQuoteId.store(0, std::memory_order_release);
    UberMarket::Clear();
    gheedQuotes.Clear();
    ClearStarterQuotes();
    marketSaleLimit.store(0, std::memory_order_release);
    // Only EndSession ends native ownership. Softcore death can rearm in
    // this game and must still reject a surviving state 0xc6 list.
    if (saveSnapshot) depthSession.EndSession();
    runGame.store(nullptr, std::memory_order_release);
    remainingMonstersChat.store(0, std::memory_order_release);
    runDeathHandled.store(false, std::memory_order_release);
    runStarterSettled.store(false, std::memory_order_release);
    runBossKillWitness.store(false, std::memory_order_release);
    runClearRetry.store(false, std::memory_order_release);
    runChoicePlacementPending.store(false, std::memory_order_release);
    CombatTelemetry::StopRoguelikeKills();
    runStage.store(0, std::memory_order_release);
    runRootLevel = 0;
    ResetAreaUsage(saveSnapshot);
    runBossDamageCount = 0;
    runObservedMissileDamage = 0;
    runOtherAttackerDamage = 0;
    runMissileDamageSample = {};
    runArrivalLevel = 0;
    abyssEntryVoice.store(0, std::memory_order_release);
    pendingPortalSound.store(0);
    lastPortalSound.store(0);
    runPlayer = nullptr;
    armedReroll = {};
    runEpoch.clear();
    runCharacterName.clear();
    runActiveSerial = 0;
    runDropError.clear();
    runDropFailureCount = 0;
    runError.clear();
    runPopulationReady.fill(false);
    for (auto& ready : runWholePopulationReady) ready.store(false, std::memory_order_relaxed);
    runRetiredDestinations.fill(false);
    runEncounters.fill(0);
    runBossUnit.fill(0);
    runBossDefeats.fill({});
    runShrineIds.fill({});
    runClearRewardIds.fill({});
    lastGoldRoll = {};
    naturalEquipmentCalls = naturalEquipmentForced = naturalEquipmentRejected = 0;
    naturalEquipmentQuality = naturalEquipmentBase = 0;
    observedAkaraPerms = observedAkaraPotions = 0;
    observedAkaraTrade = false;
    filteredAkaraPotions = 0;
    runChestIds.fill({});
    marketEquipmentDiagnostic = {};
    runChestRewardIds.fill({});
    runChestRewardCounts.fill({});
    runChestUniqueIds.fill({});
    runChestUniqueCounts.fill(0);
    runRouteNext.fill(-1);
    runRouteParent.fill(-1);
    runSetPieces.reset();
    runCleared.fill(false);
    runResume = {};
    {
        std::lock_guard<std::mutex> lock(mutex);
        choiceNames.clear();
        selectedTriggerEpochBySource.clear();
    }
    ServerMonsters::Clear();
    std::string error;
    if (!ResetZoneRows(error, nullptr, {}))
        OutputDebugStringA(("Roguelike cave TXT restoration rejected: " + error + "\n").c_str());
    if (saveSnapshot) ForgetRunOwnedObjects();
}
void RestoreRoguelikeZones() {
    autoEntrance.store(AutoEntrance::Waiting, std::memory_order_release);
    RestoreRoguelikeZones(true);
}
// S14 leaves empty corpse units linked; the save writer skips them. Never
// unlink a corpse list node without the game's full unit teardown.
struct DeathBindings {
    const BYTE* server = nullptr;
    void* (__stdcall* firstCorpse)(Inventory*) = nullptr;
    void* (__stdcall* nextCorpse)(void*) = nullptr;
    DWORD (__stdcall* corpseId)(void*) = nullptr;
};
bool BindDeathItems(DeathBindings& bound, std::string& error) {
    if (!LabProfile::VerifyServer(error) || !LabProfile::VerifyMod(error))
        return false;
    HMODULE server = GetModuleHandleA("D2Game.dll");
    HMODULE common = GetModuleHandleA("D2Common.dll");
    if (!server || !common) { error = "death item modules unavailable"; return false; }
    struct Site { DWORD offset; const BYTE* bytes; size_t size; };
    static const BYTE lookup[] = {0x85,0xc9,0x75,0x1f,0x68,0xd3,0x02};
    static const BYTE action[] = {0x51,0x85,0xff,0x56,0x8b,0xf0,0x74,0x13};
    static const BYTE remove[] = {0x51,0x53,0x57,0x8b,0x7c,0x24,0x10,0x85,0xff};
    static const BYTE starter[] = {0x55,0x8b,0x6c,0x24,0x08,0x85,0xed,0x74,0x52};
    for (const Site& site : {Site{0xE03A0,lookup,sizeof(lookup)},
            Site{0x8C810,action,sizeof(action)}, Site{0xD2D90,remove,sizeof(remove)},
            Site{0x385C0,starter,sizeof(starter)}}) {
        const BYTE* address = reinterpret_cast<const BYTE*>(server) + site.offset;
        if (!Readable(address, site.size) || memcmp(address, site.bytes, site.size)) {
            error = "unrecognized S14 death item or starter binding";
            return false;
        }
    }
    const auto ordinal = [&](unsigned number, DWORD offset, const BYTE* signature,
        size_t size) -> FARPROC {
        const BYTE* address = reinterpret_cast<const BYTE*>(common) + offset;
        FARPROC exported = GetProcAddress(common, MAKEINTRESOURCEA(number));
        return exported == reinterpret_cast<FARPROC>(address) &&
            Readable(address, size) && !memcmp(address, signature, size) ?
            exported : nullptr;
    };
    static const BYTE first[] = {0x8b,0x44,0x24,0x04,0x85,0xc0,0x74,0x08};
    static const BYTE next[] = {0x8b,0x44,0x24,0x04,0x85,0xc0,0x75,0x03};
    bound.firstCorpse = reinterpret_cast<decltype(bound.firstCorpse)>(
        ordinal(10284,0x1DD20,first,sizeof(first)));
    bound.nextCorpse = reinterpret_cast<decltype(bound.nextCorpse)>(
        ordinal(10348,0x1DC90,next,sizeof(next)));
    bound.corpseId = reinterpret_cast<decltype(bound.corpseId)>(
        ordinal(10155,0x1DC70,next,sizeof(next)));
    if (!bound.firstCorpse || !bound.nextCorpse || !bound.corpseId) {
        error = "S14 corpse list bindings unavailable";
        return false;
    }
    bound.server = reinterpret_cast<const BYTE*>(server);
    return true;
}
struct DeathItem { UnitAny* owner; UnitAny* item; };
struct DeathPlan {
    std::vector<DeathItem> items;
    std::vector<UnitAny*> stash;
    std::vector<UnitAny*> seen;
};
bool InspectSocketTree(UnitAny* item, Inventory* parent, DeathPlan& plan,
    unsigned depth, std::string& error) {
    if (depth > 8 || plan.seen.size() >= 4096 ||
        !Readable(item, sizeof(UnitAny)) || item->dwType != UNIT_ITEM ||
        !Readable(item->pItemData, sizeof(ItemData)) ||
        item->pItemData->pOwnerInventory != parent ||
        std::find(plan.seen.begin(), plan.seen.end(), item) != plan.seen.end()) {
        error = "death item or socket ownership invalid";
        return false;
    }
    plan.seen.push_back(item);
    Inventory* sockets = item->pInventory;
    if (!sockets) return true;
    if (!Readable(sockets, sizeof(Inventory)) ||
        sockets->dwSignature != 0x01020304 || sockets->pOwner != item ||
        sockets->pCursorItem) {
        error = "socket inventory invalid";
        return false;
    }
    unsigned children = 0;
    for (UnitAny* child = D2COMMON_GetItemFromInventory(sockets); child;
         child = D2COMMON_GetNextItemFromInventory(child)) {
        ++children;
        if (!Readable(child, sizeof(UnitAny)) ||
            child->dwMode != ITEM_MODE_SOCKETED_IN_ITEM ||
            !InspectSocketTree(child, sockets, plan, depth + 1, error))
            return false;
    }
    if (children != sockets->dwItemCount) {
        error = "socket child count does not match native inventory";
        return false;
    }
    return true;
}
bool InspectOwnedDeathItems(UnitAny* owner, UnitAny* player,
    DeathPlan& plan, std::string& error) {
    Inventory* inventory = owner->pInventory;
    if (!Readable(inventory, sizeof(Inventory)) ||
        inventory->dwSignature != 0x01020304 || inventory->pOwner != owner) {
        error = "death inventory ownership invalid";
        return false;
    }
    const auto item = [&](UnitAny* current, bool cursor) -> bool {
        if (!Readable(current, sizeof(UnitAny)) || current->dwType != UNIT_ITEM ||
            !Readable(current->pItemData, sizeof(ItemData)) ||
            current->pItemData->pOwnerInventory != inventory) {
            error = "owned death item invalid";
            return false;
        }
        const ItemData* data = current->pItemData;
        if (!cursor && owner == player &&
            current->dwMode == ITEM_MODE_INV_STASH_CUBE_STORE &&
            data->NodePage == NODEPAGE_STORAGE &&
            data->ItemLocation == STORAGE_STASH) {
            if (!InspectSocketTree(current, inventory, plan, 0, error))
                return false;
            plan.stash.push_back(current);
            return true;
        }
        const bool storage = current->dwMode == ITEM_MODE_INV_STASH_CUBE_STORE &&
            data->NodePage == NODEPAGE_STORAGE &&
            (data->ItemLocation == STORAGE_INVENTORY ||
             data->ItemLocation == STORAGE_CUBE);
        // S14 D2Common +0x21ACD assigns body grid slots 11/12 node 4,
        // distinct from both active equipment (3) and the stash storage ID (4).
        constexpr unsigned secondaryNode = 4;
        const bool activeSlot = data->BodyLocation >= EQUIP_HEAD &&
            data->BodyLocation <= EQUIP_GLOVES;
        const bool secondarySlot = data->BodyLocation == EQUIP_RIGHT_SECONDARY ||
            data->BodyLocation == EQUIP_LEFT_SECONDARY;
        const bool equipment = !cursor && current->dwMode == ITEM_MODE_EQUIPPED &&
            data->ItemLocation == STORAGE_NULL &&
            ((activeSlot && data->NodePage == NODEPAGE_EQUIP) ||
             (secondarySlot && data->NodePage == secondaryNode));
        const bool belt = current->dwMode == ITEM_MODE_IN_BELT &&
            data->NodePage == NODEPAGE_BELTSLOTS &&
            data->ItemLocation == STORAGE_NULL;
        const bool held = cursor && current->dwMode == ITEM_MODE_ON_CURSOR &&
            data->ItemLocation != STORAGE_STASH;
        if (!(storage || equipment || belt || held) ||
            !InspectSocketTree(current, inventory, plan, 0, error)) {
            if (error.empty()) error = "unsupported death item location";
            return false;
        }
        plan.items.push_back({owner,current});
        return true;
    };
    // PD2's cached count can drift after item transfers. Validate the complete
    // chain in both directions before removing anything, including on corpses.
    UnitAny* previous = nullptr;
    for (UnitAny* current = D2COMMON_GetItemFromInventory(inventory); current;
         current = D2COMMON_GetNextItemFromInventory(current)) {
        if (plan.items.size() + plan.stash.size() >= 4096 ||
            !item(current, false)) return false;
        if (current->pItemData->pPrevInvItem != previous ||
            (!previous && inventory->pFirstItem != current)) {
            error = "inconsistent death inventory link";
            return false;
        }
        previous = current;
    }
    if (previous != inventory->pLastItem || (!previous && inventory->pFirstItem)) {
        error = "incomplete death inventory traversal";
        return false;
    }
    // The native cursor slot is separate from the linked-item count. Its
    // ownership and uniqueness are checked by InspectSocketTree as well.
    return !inventory->pCursorItem || item(inventory->pCursorItem, true);
}
UnitAny* ResolveDeathCorpse(const DeathBindings& bound, void* game, DWORD id) {
    UnitAny* corpse = nullptr;
    const BYTE* lookup = bound.server + 0xE03A0;
    __asm {
        mov ecx, game
        mov edx, id
        xor eax, eax
        call lookup
        mov corpse, eax
    }
    return corpse;
}
bool PlanDeathItems(const DeathBindings& bound, void* game, UnitAny* player,
    DeathPlan& plan, std::string& error) {
    if (!Readable(player, sizeof(UnitAny)) || !Readable(game, 0x1320) ||
        !Readable(player->pPlayerData, 0xA0) ||
        !Readable(player->pPlayerData->pClient, 0x1C4) ||
        *reinterpret_cast<void**>(
            reinterpret_cast<BYTE*>(player->pPlayerData->pClient) + 0x1A8) != game ||
        !InspectOwnedDeathItems(player, player, plan, error)) {
        if (error.empty()) error = "death player or client invalid";
        return false;
    }
    unsigned corpseCount = 0;
    for (void* node = bound.firstCorpse(player->pInventory), *next = nullptr;
         node; node = next) {
        if (++corpseCount > 16 || !Readable(node, 0x10) || plan.seen.size() >= 4096) {
            error = "corpse list invalid";
            return false;
        }
        DWORD id = bound.corpseId(node);
        UnitAny* corpse = ResolveDeathCorpse(bound, game, id);
        if (!Readable(corpse, sizeof(UnitAny)) || corpse == player ||
            corpse->dwType != UNIT_PLAYER || corpse->dwUnitId != id) {
            error = "corpse unit lookup invalid";
            return false;
        }
        if (!(corpse->dwFlags2 & 0x04000000)) {
            error = "corpse body flag unavailable";
            return false;
        }
        if (*reinterpret_cast<void**>(
            reinterpret_cast<BYTE*>(corpse) + 0x80) != game) {
            error = "corpse game link invalid";
            return false;
        }
        if (!InspectOwnedDeathItems(corpse, player, plan, error)) return false;
        next = bound.nextCorpse(node);
        if (next == node) { error = "cyclic corpse list"; return false; }
    }
    return true;
}
bool WipeDeathItems(const DeathBindings& bound, void* game, UnitAny* player,
    const DeathPlan& plan, std::string& error) {
    const BYTE* action = bound.server + 0x8C810;
    const BYTE* remove = bound.server + 0xD2D90;
    DWORD* client = player->pPlayerData->pClient;
    for (const DeathItem& entry : plan.items) {
        UnitAny* owner = entry.owner;
        UnitAny* item = entry.item;
        if (!Readable(owner, sizeof(UnitAny)) || !Readable(item, sizeof(UnitAny)) ||
            !Readable(item->pItemData, sizeof(ItemData)) ||
            item->pItemData->pOwnerInventory != owner->pInventory) {
            error = "death item changed during cleanup";
            return false;
        }
        if (owner == player) {
            __asm {
                push ebx
                push edi
                push game
                mov eax, item
                mov edi, owner
                mov ebx, client
                call action
                pop edi
                pop ebx
            }
        }
        __asm {
            push esi
            push 0
            push game
            mov eax, owner
            mov esi, item
            call remove
            pop esi
        }
    }
    DeathPlan after;
    if (!PlanDeathItems(bound, game, player, after, error) ||
        !after.items.empty() || after.stash != plan.stash) {
        if (error.empty()) error = "death inventory not empty or stash changed";
        return false;
    }
    return true;
}
bool StarterKitReady(UnitAny* player, std::string& error) {
    sgptDataTable* tables = Tables();
    if (!tables || player->dwTxtFileNo > 6 ||
        tables->dwCharsStatsRecs <= player->dwTxtFileNo ||
        !Readable(tables->pCharStatsTxt,
            size_t(tables->dwCharsStatsRecs) * sizeof(CharStatsTxt))) {
        error = "starter class row unavailable";
        return false;
    }
    const BYTE* kit = reinterpret_cast<const BYTE*>(
        &tables->pCharStatsTxt[player->dwTxtFileNo].dwItem1);
    unsigned count = 0;
    for (unsigned index = 0; index < 10; ++index) {
        DWORD code = 0;
        memcpy(&code, kit + index * 8, sizeof(code));
        const BYTE quantity = kit[index * 8 + 5];
        if (!quantity) continue;
        int baseId = -1;
        if (!code || quantity > 16 ||
            !D2COMMON_GetItemTextFromItemCode(code, &baseId)) {
            error = "starter kit item invalid";
            return false;
        }
        if ((code & 0x00ffffffu) == 0x00646972u) {
            error = "Horadric Almanac cannot be a starter kit item";
            return false;
        }
        count += quantity;
    }
    if (!count || count > 64) { error = "starter kit count invalid"; return false; }
    return true;
}
bool CreateDeathStarterKit(const DeathBindings& bound, void* game,
    UnitAny* player, std::string& error) {
    auto nativeStarter = reinterpret_cast<void (__stdcall*)(UnitAny*, void*)>(
        const_cast<BYTE*>(bound.server + 0x385C0));
    nativeStarter(player, game);
    const BYTE* kit = reinterpret_cast<const BYTE*>(
        &Tables()->pCharStatsTxt[player->dwTxtFileNo].dwItem1);
    for (unsigned index = 0; index < 10; ++index) {
        DWORD code = 0;
        memcpy(&code, kit + index * 8, sizeof(code));
        if (!kit[index * 8 + 5]) continue;
        unsigned matches = 0;
        for (UnitAny* item = D2COMMON_GetItemFromInventory(player->pInventory);
             item; item = D2COMMON_GetNextItemFromInventory(item)) {
            if (!Readable(item, sizeof(UnitAny)) || item->dwType != UNIT_ITEM ||
                !Readable(item->pItemData, sizeof(ItemData)) ||
                item->pItemData->pOwnerInventory != player->pInventory) {
                error = "starter inventory invalid";
                return false;
            }
            const ItemsTxt* text = D2COMMON_GetItemText(item->dwTxtFileNo);
            if (Readable(text, sizeof(ItemsTxt)) && text->dwcode == code &&
                item->pItemData->ItemLocation != STORAGE_STASH &&
                (!kit[index * 8 + 4] ||
                 (item->dwMode == ITEM_MODE_EQUIPPED &&
                  item->pItemData->BodyLocation == kit[index * 8 + 4])))
                ++matches;
        }
        if (matches < kit[index * 8 + 5]) {
            error = "native starter kit incomplete; never retry builder";
            return false;
        }
    }
    for (UnitAny* item = D2COMMON_GetItemFromInventory(player->pInventory);
         item; item = D2COMMON_GetNextItemFromInventory(item)) {
        if (!Readable(item, sizeof(UnitAny)) || item->dwType != UNIT_ITEM ||
            !Readable(item->pItemData, sizeof(ItemData))) {
            error = "starter inventory invalid after native builder";
            return false;
        }
        const ItemsTxt* text = D2COMMON_GetItemText(item->dwTxtFileNo);
        if (!Readable(text, sizeof(ItemsTxt))) {
            error = "starter item base unavailable after native builder";
            return false;
        }
        if ((text->dwcode & 0x00ffffffu) == 0x00646972u &&
            item->pItemData->ItemLocation != STORAGE_STASH) {
            error = "native starter builder granted a Horadric Almanac";
            return false;
        }
    }
    return true;
}
void HandleRunDeath() {
    void* game = runGame.load(std::memory_order_acquire);
    UnitAny* player = runPlayer;
    if (game && Readable(player, sizeof(UnitAny)) &&
        (player->dwMode == PLAYER_MODE_DEATH ||
         player->dwMode == PLAYER_MODE_DEAD))
        depthSnapshot.store({}, std::memory_order_release);
    if (!game || !Readable(player, sizeof(UnitAny))) return;
    if (player->dwMode != PLAYER_MODE_DEAD) {
        if (player->dwMode != PLAYER_MODE_DEATH)
            runDeathHandled.store(false, std::memory_order_release);
        return;
    }
    if (runDeathHandled.load(std::memory_order_acquire)) return;
    AbyssTelemetry::Outcome(AbyssTelemetry::Death);
    const auto mode = CharacterState::GetDeathMode(player);
    if (mode == CharacterState::DeathMode::Hardcore) return;
    if (mode != CharacterState::DeathMode::Softcore) {
        OutputDebugStringA("Roguelike death reset skipped: character mode unavailable\n");
        return;
    }
    DeathBindings bound;
    DeathPlan plan;
    std::string error;
    if (!BindDeathItems(bound, error) || !StarterKitReady(player, error) ||
        !PlanDeathItems(bound, game, player, plan, error)) {
        runError = "death preflight rejected: " + error;
        OutputDebugStringA(("Roguelike " + runError + "\n").c_str());
        return;
    }
    if (!DeleteRunSnapshot(player, error)) {
        runError = "death reset could not remove run snapshot: " + error;
        OutputDebugStringA(("Roguelike " + runError + "\n").c_str());
        return;
    }
    if (runDeathHandled.exchange(true, std::memory_order_acq_rel)) return;
    const bool inventoryReset = WipeDeathItems(bound, game, player, plan, error);
    if (!inventoryReset)
        OutputDebugStringA(("Roguelike death inventory reset failed: " +
            error + "\n").c_str());
    const bool reset = inventoryReset &&
        CharacterState::ResetToLevelOne(game, player, error);
    if (inventoryReset && !reset)
        OutputDebugStringA(("Roguelike Softcore progression reset failed: " +
            error + "\n").c_str());
    // Restore equipment even if progression failed after the run items were
    // removed; do not call the builder if inventory cleanup was incomplete.
    const bool starter = inventoryReset &&
        CreateDeathStarterKit(bound, game, player, error);
    if (inventoryReset && !starter)
        OutputDebugStringA(("Roguelike starter kit restoration failed: " +
            error + "\n").c_str());
    const json portalCleanup = RemoveRunOwnedObjects(game, player);
    if (!portalCleanup.value("ok", false))
        OutputDebugStringA(("Roguelike death portal cleanup uncertain: " +
            portalCleanup.dump() + "\n").c_str());
    RestoreRoguelikeZones(false);
    if (reset && starter && portalCleanup.value("ok", false))
        autoEntrance.store(AutoEntrance::Waiting, std::memory_order_release);
    {
        std::lock_guard<std::mutex> lock(mutex);
        lastRunSnapshotStatus["death_reset"] = reset && inventoryReset && starter;
        lastRunSnapshotStatus["inventory_reset"] = inventoryReset;
        lastRunSnapshotStatus["starter_kit"] = starter;
        lastRunSnapshotStatus["portal_cleanup"] = portalCleanup;
        if (!reset || !inventoryReset || !starter)
            lastRunSnapshotStatus["death_reset_error"] = error;
    }
}
json RunSnapshotStatus() {
    std::lock_guard<std::mutex> lock(mutex);
    return lastRunSnapshotStatus;
}
void EnsureInstalled() {
    if (originalChat && hookPairReady.load(std::memory_order_acquire)) return;
    std::string error;
    if (!originalChat && !Install(error))
        OutputDebugStringA(("Native chat hook not installed: " + error + "\n").c_str());
    else if (!InstallClick(error))
        OutputDebugStringA(("Native item-use/click hooks not installed: " + error + "\n").c_str());
}
json Request(const json& args) {
    if (!args.is_object() || !args.contains("request_id") || !args["request_id"].is_string()) return Failure("request_id is required");
    std::string id = args["request_id"].get<std::string>();
    if (id.size() != 32 || id.find_first_not_of("0123456789abcdef") != std::string::npos) return Failure("request_id must be 32 lowercase hex characters");
    std::string fingerprint = "item:" + args.dump();
    json cached = Cached(id, fingerprint);
    if (!cached.is_null()) return cached;
    if (!IsGameReady()) return Failure("game is not ready");
    UnitAny* player = D2CLIENT_GetPlayerUnit();
    if (!player || player->dwType != UNIT_PLAYER) return Failure("player unavailable");
    auto pending = std::make_shared<Pending>(); pending->id = id; pending->fingerprint = std::move(fingerprint); pending->playerId = player->dwUnitId;
    if (args.contains("expected_epoch")) {
        if (!args["expected_epoch"].is_string() || args["expected_epoch"].get_ref<const std::string&>().empty())
            return Failure("invalid expected_epoch");
        pending->expectedEpoch = args["expected_epoch"].get_ref<const std::string&>();
    }
    if (!args.contains("quality") || !args["quality"].is_string()) return Failure("quality is required");
    std::string quality = args["quality"].get<std::string>();
    if (quality == "normal") pending->quality = 2;
    else if (quality == "magic") pending->quality = 4;
    else if (quality == "rare") pending->quality = 6;
    else if (quality == "unique") pending->quality = 7;
    else if (quality == "set") pending->quality = 5;
    else return Failure("quality must be normal, magic, rare, unique or set");
    int64_t number;
    if (args.contains("item_level")) { if (!Integer(args["item_level"], 1, 99, number)) return Failure("item_level must be 1..99"); pending->level = static_cast<int>(number); }
    if (args.contains("seed")) { if (!Integer(args["seed"], 0, UINT32_MAX, number)) return Failure("seed must be uint32"); pending->seed = static_cast<DWORD>(number); }
    sgptDataTable* all = Tables();
    if (!all) return Failure("loaded item tables unavailable");
    std::string code;
    if (args.contains("code")) { if (!args["code"].is_string()) return Failure("code must be an exact base code"); code = args["code"].get<std::string>(); }
    if (pending->quality == 7) {
        if (!all->dwUniqItemsRecs || all->dwUniqItemsRecs > 32768 ||
            !Readable(all->pUniqueItemsTxt, all->dwUniqItemsRecs * sizeof(UniqueItemsTxt))) return Failure("unique table unavailable");
        if (args.contains("unique_id") == args.contains("unique_name")) return Failure("exactly one unique_id or unique_name is required");
        if (args.contains("unique_id")) {
            if (!Integer(args["unique_id"], 0, all->dwUniqItemsRecs - 1, number)) return Failure("unique_id is outside loaded table");
            pending->uniqueId = static_cast<int>(number);
        } else {
            if (!args["unique_name"].is_string()) return Failure("unique_name must be an exact table key");
            std::string name = args["unique_name"].get<std::string>();
            for (DWORD i = 0; i < all->dwUniqItemsRecs; ++i) {
                const auto& record = all->pUniqueItemsTxt[i];
                if (name == std::string(record.szName, strnlen(record.szName, sizeof(record.szName)))) {
                    if (pending->uniqueId >= 0) return Failure("unique name is ambiguous; use unique_id");
                    pending->uniqueId = static_cast<int>(i);
                }
            }
            if (pending->uniqueId < 0) return Failure("unique_name not found in loaded table");
        }
        const auto& unique = all->pUniqueItemsTxt[pending->uniqueId];
        std::string expected = GetItemCode(unique.szCode);
        if (!code.empty() && code != expected) return Failure("unique base code does not match");
        if (!(unique.dwUniqueItemFlags & 1) || unique.wLvl > pending->level) return Failure("unique is disabled or above requested item_level");
        code = std::move(expected);
    } else if (args.contains("unique_id") || args.contains("unique_name")) return Failure("unique identity requires unique quality");
    if (pending->quality == 5) {
        if (args.contains("set_item_id") == args.contains("set_item_name"))
            return Failure("exactly one set_item_id or set_item_name is required");
        if (!all->dwSetItemsRecs || all->dwSetItemsRecs > 32768 ||
            !Readable(all->pSetItemsTxt, size_t(all->dwSetItemsRecs) * sizeof(SetItemsTxt)) ||
            !all->dwSetsRecs || all->dwSetsRecs > 32768 ||
            !Readable(all->pSetsTxt, size_t(all->dwSetsRecs) * sizeof(SetsTxt)))
            return Failure("set tables unavailable");
        if (args.contains("set_item_id")) {
            if (!Integer(args["set_item_id"], 0, all->dwSetItemsRecs - 1, number))
                return Failure("set_item_id is outside loaded table");
            pending->setId = static_cast<int>(number);
        } else {
            if (!args["set_item_name"].is_string()) return Failure("set_item_name must be an exact table key");
            const std::string name = args["set_item_name"].get<std::string>();
            if (name.empty()) return Failure("set_item_name must be an exact table key");
            for (DWORD i = 0; i < all->dwSetItemsRecs; ++i) {
                const auto& record = all->pSetItemsTxt[i];
                if (name == std::string(record.szName, strnlen(record.szName, sizeof(record.szName)))) {
                    if (pending->setId >= 0) return Failure("set item name is ambiguous; use set_item_id");
                    pending->setId = static_cast<int>(i);
                }
            }
            if (pending->setId < 0) return Failure("set_item_name not found in loaded table");
        }
        const auto& piece = all->pSetItemsTxt[pending->setId];
        if (piece.nSetId >= all->dwSetsRecs ||
            piece.wLvl > pending->level) return Failure("set item unavailable at requested item_level");
        const std::string expected = GetItemCode(piece.szCode);
        if (!code.empty() && code != expected) return Failure("set item base code does not match");
        code = expected;
    } else if (args.contains("set_item_id") || args.contains("set_item_name"))
        return Failure("set item identity requires set quality");
    D2ItemDataTbl* bases = D2COMMON_10535_DATATBLS_GetItemDataTables();
    if (!bases || bases->nItemsTxtRecordCount <= 0 || bases->nItemsTxtRecordCount > 32768 ||
        !Readable(bases->pItemsTxt, bases->nItemsTxtRecordCount * sizeof(ItemsTxt))) return Failure("base table unavailable");
    for (int i = 0; i < bases->nItemsTxtRecordCount; ++i) if (Code(bases->pItemsTxt[i]) == code) {
        if (pending->baseId >= 0) return Failure("base code is ambiguous"); pending->baseId = i;
    }
    if (pending->baseId < 0 || !bases->pItemsTxt[pending->baseId].bspawnable) return Failure("base code not found or not spawnable");
    auto affixes = [&](const char* key, std::array<int,3>& output, bool prefix) -> bool {
        if (!args.contains(key)) return true;
        if (!args[key].is_array() || args[key].size() > (pending->quality == 4 ? 1u : 3u) ||
            (pending->quality != 4 && pending->quality != 6)) return false;
        D2MagicAffixDataTbl* table = D2COMMON_10492_DATATBLS_GetMagicAffixDataTables();
        if (!table || table->nMagicAffixTxtRecordCount <= 0 || table->nMagicAffixTxtRecordCount > 32768) return false;
        for (size_t i = 0; i < args[key].size(); ++i) {
            int64_t value;
            if (!Integer(args[key][i], 1, table->nMagicAffixTxtRecordCount, value)) return false;
            const AutoMagicTxt* record = table->pMagicAffixTxt + value - 1;
            if (!Readable(record,sizeof(*record)) || !record->wSpawnable ||
                (pending->quality == 6 && !record->nRare) ||
                (prefix ? (record < table->pMagicPrefix || record >= table->pAutoMagic) : (record < table->pMagicSuffix || record >= table->pMagicPrefix))) return false;
            output[i] = static_cast<int>(value);
        }
        return true;
    };
    if (!affixes("prefixes", pending->prefixes, true) || !affixes("suffixes", pending->suffixes, false)) return Failure("affixes must be compatible loaded prefix/suffix spawn IDs of the requested quality");
    pending->exactAffixes = args.contains("prefixes") || args.contains("suffixes");
    if (args.contains("stats")) {
        if (!args["stats"].is_array() || args["stats"].size() > 32 || !all->dwItemStatCostRecs || all->dwItemStatCostRecs > 4096 ||
            !Readable(all->pItemStatCostTxt, all->dwItemStatCostRecs * sizeof(ItemStatCostTxt))) return Failure("invalid or unavailable property specification");
        for (const auto& value : args["stats"]) {
            int64_t stat, layer = 0, amount;
            if (!value.is_object() || !value.contains("stat_id") || !value.contains("value") ||
                !Integer(value["stat_id"], 0, all->dwItemStatCostRecs - 1, stat) ||
                !Integer(value["value"], INT32_MIN, INT32_MAX, amount) ||
                (value.contains("layer") && !Integer(value["layer"], 0, UINT16_MAX, layer))) return Failure("invalid property stat, layer or value");
            const auto& cost = all->pItemStatCostTxt[stat];
            if (!cost.bSaveBits || cost.bSaveBits > 32 || cost.bEncode || cost.bValShift ||
                cost.dwSaveParamBits > 16 || (!cost.dwSaveParamBits && layer) ||
                (cost.dwSaveParamBits && uint64_t(layer) >= (uint64_t(1) << cost.dwSaveParamBits))) return Failure("property needs an unsupported encoded/scaled representation");
            int64_t encoded = amount + cost.dwSaveAdd;
            if (encoded < 0 || uint64_t(encoded) >= (uint64_t(1) << cost.bSaveBits)) return Failure("property value is not representable by the loaded item save format");
            for (const auto& prior : pending->properties) if (prior.id == stat && prior.layer == layer) return Failure("duplicate property stat/layer");
            pending->properties.push_back({static_cast<int>(stat), static_cast<int>(amount), static_cast<WORD>(layer)});
        }
    }
    return Submit(pending);
}
json StartRoguelikeRun(const json& args) {
    std::string id, epoch;
    if (!args.is_object() || args.size() != 2 || !PortalNonce(args, id, epoch))
        return Failure("request_id and current expected_epoch required");
    const std::string fingerprint = "roguelike-start:" + args.dump();
    json cached = Cached(id, fingerprint);
    if (!cached.is_null()) return cached;
    cached = PortalCache(id, fingerprint);
    if (!cached.is_null()) return cached;
    UnitAny* player = D2CLIENT_GetPlayerUnit();
    if (!PortalArea(player, 1)) return Failure("start requires Rogue Encampment");
    auto pending = std::make_shared<Pending>();
    pending->id = id;
    pending->fingerprint = fingerprint;
    pending->expectedEpoch = epoch;
    pending->playerId = player->dwUnitId;
    pending->runStart = true;
    if (!ReservePortalNonce(id, fingerprint, {{"ok", false}, {"status", "unconfirmed"},
        {"request_id", id}})) return Failure("start nonce capacity reached");
    json receipt = Submit(pending);
    {
        std::lock_guard<std::mutex> lock(mutex);
        if (pending->completed && !pending->result.is_null())
            portalReceipts.at(id).second = pending->result;
        else portalReceipts.at(id).second = receipt;
    }
    return receipt;
}
json ArmRoguelikeRun(const json& args) {
    std::string id, epoch;
    if (!args.is_object() || args.size() != 2 || !PortalNonce(args, id, epoch))
        return Failure("request_id and current expected_epoch required");
    const std::string fingerprint = "roguelike-arm:" + args.dump();
    json cached = Cached(id, fingerprint);
    if (!cached.is_null()) return cached;
    cached = PortalCache(id, fingerprint);
    if (!cached.is_null()) return cached;
    UnitAny* player = D2CLIENT_GetPlayerUnit();
    if (!PortalArea(player, 20)) return Failure("arm requires the Tower arena");
    auto pending = std::make_shared<Pending>();
    pending->id = id;
    pending->fingerprint = fingerprint;
    pending->expectedEpoch = epoch;
    pending->playerId = player->dwUnitId;
    pending->runArm = true;
    if (!ReservePortalNonce(id, fingerprint, {{"ok", false}, {"status", "unconfirmed"},
        {"request_id", id}})) return Failure("arm nonce capacity reached");
    json receipt = Submit(pending);
    {
        std::lock_guard<std::mutex> lock(mutex);
        if (pending->completed && !pending->result.is_null())
            portalReceipts.at(id).second = pending->result;
        else portalReceipts.at(id).second = receipt;
    }
    return receipt;
}
Pending::Zone ExplicitZone(int area, int monsterClass, int monsterLevel,
    int density, int magicFind) {
    Pending::Zone zone{area, monsterClass, monsterLevel, density, magicFind};
    zone.monsterClasses[0] = monsterClass;
    zone.monsterClassCount = 1;
    if (magicFind) {
        zone.affixes.magicFind = magicFind;
        zone.affixes.stats[zone.affixes.statCount++] = {370, 0, 1080, magicFind};
    }
    return zone;
}
bool TestZoneInteger(const json& args, const char* key, int64_t minimum,
    int64_t maximum, int64_t& value) {
    return args.contains(key) && Integer(args.at(key), minimum, maximum, value);
}
bool ParseTestZoneFields(const json& args, int64_t& monsterClass,
    int64_t& monsterLevel, int64_t& density, int64_t& magicFind,
    int64_t& runLevel, std::string& error) {
    if (!TestZoneInteger(args, "monster_class", 0, 32767, monsterClass)) {
        error = "invalid test-zone monster class";
        return false;
    }
    if (!TestZoneInteger(args, "monster_level", 1, 99, monsterLevel)) {
        error = "invalid test-zone monster level";
        return false;
    }
    if (!TestZoneInteger(args, "density", 0, 4480, density)) {
        error = "invalid test-zone density";
        return false;
    }
    if (!TestZoneInteger(args, "magic_find", 0, 300, magicFind)) {
        error = "invalid test-zone magic find";
        return false;
    }
    runLevel = 0;
    if (args.contains("run_level") &&
        !TestZoneInteger(args, "run_level", 1, INT_MAX, runLevel)) {
        error = "invalid test-zone run level";
        return false;
    }
    return true;
}
bool ParseTestZoneKind(const json& args, Pending::ZoneKind& kind,
    std::string& error) {
    std::string type = "monster";
    if (args.contains("zone_type")) {
        if (!args["zone_type"].is_string()) {
            error = "zone_type must be a supported string";
            return false;
        }
        type = args["zone_type"].get<std::string>();
    }
    if (type == "monster") kind = Pending::ZoneKind::Monster;
    else if (type == "boss") kind = Pending::ZoneKind::Boss;
    else if (type == "merchant") kind = Pending::ZoneKind::Merchant;
    else if (type == "shrine") kind = Pending::ZoneKind::Shrine;
    else if (type == "chest") kind = Pending::ZoneKind::Chest;
    else if (type == "armory") kind = Pending::ZoneKind::Armory;
    else if (type == "imbue") kind = Pending::ZoneKind::Imbue;
    else if (type == "malus") kind = Pending::ZoneKind::Malus;
    else if (type == "treasure_fallen") kind = Pending::ZoneKind::TreasureFallen;
    else if (type == "evil_urns") kind = Pending::ZoneKind::EvilUrns;
    else if (type == "forge") kind = Pending::ZoneKind::Forge;
    else {
        error = "unknown test zone_type";
        return false;
    }
    return true;
}
bool ParseTestZoneRewardFocus(const json& args, Pending::ZoneKind kind,
    Pending::RewardFocus& reward, std::string& error) {
    reward = Pending::RewardFocus::Equipment;
    if (!args.contains("reward_focus")) return true;
    const json& value = args["reward_focus"];
    if ((kind != Pending::ZoneKind::Monster &&
         !BossZone(kind)) || !value.is_string()) {
        error = "reward_focus is supported only for combat test zones";
        return false;
    }
    if (value == "equipment") reward = Pending::RewardFocus::Equipment;
    else if (value == "socketables") reward = Pending::RewardFocus::Socketables;
    else if (value == "unique") reward = Pending::RewardFocus::Unique;
    else if (value == "set") reward = Pending::RewardFocus::Set;
    else if (value == "jewelry") reward = Pending::RewardFocus::Jewelry;
    else if (value == "charms") reward = Pending::RewardFocus::Charms;
    else {
        error = "unsupported test-zone reward_focus";
        return false;
    }
    return true;
}
bool ParseTestZoneSuperunique(const json& args, Pending::ZoneKind kind,
    int64_t& superuniqueId, std::string& error) {
    superuniqueId = -1;
    if (!args.contains("boss_superunique_id")) return true;
    if (kind != Pending::ZoneKind::Boss ||
        !TestZoneInteger(args, "boss_superunique_id", 0, 32767, superuniqueId)) {
        error = "boss_superunique_id requires a boss zone and valid catalog ID";
        return false;
    }
    return true;
}
bool ValidateTestZoneContents(Pending::ZoneKind kind, int64_t monsterClass,
    int64_t density, int64_t magicFind, std::string& error) {
    if (kind == Pending::ZoneKind::Monster && density == 0) {
        error = "monster test zones require positive density";
        return false;
    }
    if (kind != Pending::ZoneKind::Monster && density != 0) {
        error = "non-monster test zones require zero density";
        return false;
    }
    const bool noncombat = kind == Pending::ZoneKind::Merchant ||
        kind == Pending::ZoneKind::Shrine || kind == Pending::ZoneKind::Chest ||
        SummitEvent(kind);
    if (noncombat && (monsterClass != 5 || magicFind != 0)) {
        error = "noncombat test zones require the native noncombat roster";
        return false;
    }
    return true;
}
bool ParseTestMerchantRoles(const json& args, Pending::ZoneKind kind,
    Pending::Zone& zone, std::string& error) {
    if (args.contains("market_act")) {
        int64_t act;
        if (kind != Pending::ZoneKind::Merchant || !Integer(args["market_act"], 1, 5, act)) {
            error = "market_act requires a merchant test zone and Act 1–5";
            return false;
        }
        zone.marketAct = static_cast<int>(act);
    } else if (kind == Pending::ZoneKind::Merchant) {
        std::minstd_rand random(GetTickCount());
        zone.marketAct = std::uniform_int_distribution<int>(1, 5)(random);
    }
    if (!args.contains("merchant_roles")) return true;
    if (kind != Pending::ZoneKind::Merchant) {
        error = "merchant_roles is valid only for merchant test zones";
        return false;
    }
    const json& classes = args["merchant_roles"];
    if (!classes.is_array() || classes.size() != 3) {
        error = "merchant_roles must contain three distinct trade-role NPC class IDs";
        return false;
    }
    zone.merchantRoleClasses.fill(0);
    unsigned count = 0;
    for (const json& value : classes) {
        int64_t classId;
        if (!Integer(value, 0, 32767, classId) ||
            !MerchantQuality::IsRandomMerchantNpcClass(
                static_cast<int>(classId))) {
            error = "merchant_roles contains an unauthenticated role NPC class";
            return false;
        }
        for (unsigned previous = 0; previous < count; ++previous)
            if (zone.merchantRoleClasses[previous] == classId) {
                error = "merchant_roles cannot contain duplicate NPC classes";
                return false;
            }
        zone.merchantRoleClasses[count++] = static_cast<int>(classId);
    }
    zone.merchantRoleOverride = true;
    return true;
}

bool ParseTestZone(const json& args, int level,
    Pending::Zone& zone, std::string& error) {
    int64_t monsterClass, monsterLevel, density, magicFind, superuniqueId, runLevel;
    if (!ParseTestZoneFields(args, monsterClass, monsterLevel, density,
                             magicFind, runLevel, error)) return false;
    Pending::ZoneKind kind;
    Pending::RewardFocus reward;
    if (!ParseTestZoneKind(args, kind, error)) return false;
    if (!ParseTestZoneRewardFocus(args, kind, reward, error)) return false;
    if (!ParseTestZoneSuperunique(args, kind, superuniqueId, error)) return false;
    if (!ValidateTestZoneContents(kind, monsterClass, density, magicFind, error))
        return false;
    zone = ExplicitZone(level, static_cast<int>(monsterClass),
        static_cast<int>(monsterLevel), static_cast<int>(density),
        static_cast<int>(magicFind));
    if (kind != Pending::ZoneKind::Monster) {
        if (args.contains("monster_classes")) {
            error = "monster_classes is valid only for normal monster zones";
            return false;
        }
        zone.monsterClasses.fill(0);
        zone.monsterClassCount = 0;
    } else if (args.contains("monster_classes")) {
        const json& classes = args["monster_classes"];
        if (!classes.is_array() || classes.empty() ||
            classes.size() > zone.monsterClasses.size()) {
            error = "monster_classes must contain one to four class IDs";
            return false;
        }
        zone.monsterClasses.fill(0);
        zone.monsterClassCount = 0;
        for (const json& value : classes) {
            int64_t classId;
            if (!Integer(value, 0, 32767, classId) ||
                (!zone.monsterClassCount && classId != monsterClass)) {
                error = "monster_classes must start with monster_class and contain valid IDs";
                return false;
            }
            for (unsigned previous = 0; previous < zone.monsterClassCount; ++previous)
                if (zone.monsterClasses[previous] == classId) {
                    error = "monster_classes cannot contain duplicates";
                    return false;
                }
            zone.monsterClasses[zone.monsterClassCount++] =
                static_cast<int>(classId);
        }
    }
    zone.absoluteDepth = static_cast<int>(runLevel);
    if (args.contains("boss_extras")) {
        const auto& extras = args["boss_extras"];
        if (kind != Pending::ZoneKind::Boss || !extras.is_array() ||
            extras.empty() || extras.size() > 2 || superuniqueId >= 0) {
            error = "invalid additional bosses";
            return false;
        }
        for (size_t i = 0; i < extras.size(); ++i) {
            int64_t id;
            if (!Integer(extras[i], 0, 32767, id)) {
                error = "invalid boss class";
                return false;
            }
            (i ? zone.bossFormation.third : zone.bossFormation.second) = static_cast<int>(id);
        }
    }
    if (args.contains("encounter")) {
        if (kind != Pending::ZoneKind::Monster || !args["encounter"].is_object()) {
            error = "encounter overrides require a monster zone";
            return false;
        }
        zone.encounter = args["encounter"];
    }
    zone.testOnly = true;
    zone.kind = kind;
    if (!ParseTestMerchantRoles(args, kind, zone, error)) return false;
    zone.reward = reward;
    zone.bossSuperuniqueId = static_cast<int>(superuniqueId);
    if (kind == Pending::ZoneKind::Shrine) {
        zone.otherShrine = 6;
        zone.secondOtherShrine = 7;
    }
    return true;
}
bool ParseTestZoneEndpoints(const json& args, int& from, int& to,
    std::string& error) {
    int64_t source, destination;
    if (!TestZoneInteger(args, "from_level", 13, 254, source) ||
        !TestZoneInteger(args, "to_level", 13, 254, destination)) {
        error = "invalid test-zone source or destination level";
        return false;
    }
    if ((source != 20 && !IsRunArenaLevel(static_cast<int>(source))) ||
        !IsRunArenaLevel(static_cast<int>(destination)) || destination == source) {
        error = "only current arena to unused distinct cave choices are permitted";
        return false;
    }
    from = static_cast<int>(source);
    to = static_cast<int>(destination);
    return true;
}
bool ParseTestZoneTrigger(const json& args, std::string& id,
    std::string& epoch, int& from, int& to, Pending::Zone& zone,
    std::string& error) {
    if (!args.is_object() || !PortalNonce(args, id, epoch)) {
        error = "request_id and expected_epoch required";
        return false;
    }
    const size_t expected = 8 + args.contains("zone_type") +
        args.contains("boss_superunique_id") + args.contains("run_level") +
        args.contains("reward_focus") + args.contains("monster_classes") +
        args.contains("merchant_roles") + args.contains("market_act") +
        args.contains("boss_extras") + args.contains("encounter");
    if (args.size() != expected) {
        error = "unexpected test-zone arguments";
        return false;
    }
    if (!ParseTestZoneEndpoints(args, from, to, error)) return false;
    return ParseTestZone(args, to, zone, error);
}
json ConfigureRoguelikeZone(const json& args) {
    std::string id, epoch;
    if (!args.is_object() || args.size() != 7 || !PortalNonce(args, id, epoch))
        return Failure("request_id, expected_epoch, cave roll and magic_find required");
    int64_t level, monsterClass, monsterLevel, density, magicFind;
    if (!args.contains("to_level") || !args.contains("monster_class") ||
        !args.contains("monster_level") || !args.contains("density") ||
        !args.contains("magic_find") ||
        !Integer(args["to_level"], 13, 254, level) ||
        !IsRunArenaLevel(static_cast<int>(level)) ||
        !Integer(args["monster_class"], 0, 32767, monsterClass) ||
        !Integer(args["monster_level"], 1, 99, monsterLevel) ||
        !Integer(args["density"], 1, 4480, density) ||
        !Integer(args["magic_find"], 0, 300, magicFind))
        return Failure("invalid arena level, monster class, monster level, density or magic_find");
    const std::string fingerprint = "roguelike-zone:" + args.dump();
    json cached = Cached(id, fingerprint);
    if (!cached.is_null()) return cached;
    cached = PortalCache(id, fingerprint);
    if (!cached.is_null()) return cached;
    UnitAny* player = D2CLIENT_GetPlayerUnit();
    if (!player || player->dwType != UNIT_PLAYER) return Failure("player unavailable");
    auto pending = std::make_shared<Pending>();
    pending->id = id;
    pending->fingerprint = fingerprint;
    pending->expectedEpoch = epoch;
    pending->playerId = player->dwUnitId;
    pending->zoneJob = ExplicitZone(static_cast<int>(level), static_cast<int>(monsterClass),
        static_cast<int>(monsterLevel), static_cast<int>(density), static_cast<int>(magicFind));
    if (!ReservePortalNonce(id, fingerprint, {{"ok", false}, {"status", "unconfirmed"},
            {"request_id", id}})) return Failure("mutation nonce capacity reached");
    json receipt = Submit(pending);
    {
        std::lock_guard<std::mutex> lock(mutex);
        if (pending->completed && !pending->result.is_null())
            portalReceipts.at(id).second = std::move(pending->result);
        else if (!pending->completed) portalReceipts.at(id).second = receipt;
    }
    return receipt;
}
json GetRoguelikeLevels(const json& args) {
    std::string id, epoch;
    if (!args.is_object() || (args.size() != 2 && args.size() != 3) ||
        !PortalNonce(args, id, epoch) ||
        (args.size() == 3 && !args.contains("include_summit_leases")) ||
        (args.contains("include_summit_leases") &&
         !args["include_summit_leases"].is_boolean()))
        return Failure("request_id, expected_epoch and optional include_summit_leases required");
    const std::string fingerprint = "roguelike-levels:" + args.dump();
    json cached = Cached(id, fingerprint);
    if (!cached.is_null()) return cached;
    cached = PortalCache(id, fingerprint);
    if (!cached.is_null()) return cached;
    UnitAny* player = D2CLIENT_GetPlayerUnit();
    if (!player || player->dwType != UNIT_PLAYER) return Failure("player unavailable");
    auto pending = std::make_shared<Pending>();
    pending->id = id;
    pending->fingerprint = fingerprint;
    pending->expectedEpoch = epoch;
    pending->playerId = player->dwUnitId;
    pending->levelInventory = true;
    pending->includeSummitLeases =
        args.value("include_summit_leases", false);
    return Submit(pending);
}
json CreateRoguelikePortal(const json& args) {
    std::string id, epoch;
    if (args.size() != 4 || !PortalNonce(args, id, epoch))
        return Failure("request_id, current expected_epoch and two levels required");
    int64_t from, to;
    if (!args.contains("from_level") || !args.contains("to_level") ||
        !Integer(args["from_level"], 1, 254, from) ||
        !Integer(args["to_level"], 13, 254, to) ||
        !((from == 1 && to == 20) ||
          ((from == 20 || IsRunArenaLevel(static_cast<int>(from))) &&
           IsRunArenaLevel(static_cast<int>(to)) && to != from)))
        return Failure("only town to tower or tower/arena to distinct unused arena permitted");
    const std::string fingerprint = "roguelike-portal:" + args.dump();
    json cached = Cached(id, fingerprint);
    if (!cached.is_null()) return cached;
    cached = PortalCache(id, fingerprint);
    if (!cached.is_null()) return cached;
    UnitAny* player = D2CLIENT_GetPlayerUnit();
    if (!PortalArea(player, static_cast<int>(from))) return Failure("wrong source area");
    std::string imageError;
    if (!VerifiedPortalEntry(imageError)) return Failure(imageError);
    auto pending = std::make_shared<Pending>();
    pending->id = id;
    pending->fingerprint = fingerprint;
    pending->expectedEpoch = epoch;
    pending->playerId = player->dwUnitId;
    pending->portalJob = std::make_pair(static_cast<int>(from), static_cast<int>(to));
    if (!ReservePortalNonce(id, fingerprint, {{"ok", false}, {"status", "unconfirmed"},
            {"request_id", id}})) return Failure("portal nonce capacity reached");
    RememberOwned(pending);
    json receipt = Submit(pending);
    {
        std::lock_guard<std::mutex> lock(mutex);
        if (pending->completed) {
            if (!pending->result.is_null())
                portalReceipts.at(id).second = std::move(pending->result);
        } else portalReceipts.at(id).second = receipt;
    }
    return receipt;
}
json CreateRoguelikeTrigger(const json& args) {
    std::string id, epoch, zoneError;
    int from, to;
    Pending::Zone zone{};
    if (!ParseTestZoneTrigger(args, id, epoch, from, to, zone, zoneError))
        return Failure(zoneError);
    const std::string fingerprint = "roguelike-trigger:" + args.dump();
    json cached = Cached(id, fingerprint);
    if (!cached.is_null()) return cached;
    cached = PortalCache(id, fingerprint);
    if (!cached.is_null()) return cached;
    UnitAny* player = D2CLIENT_GetPlayerUnit();
    if (!PortalArea(player, from)) return Failure("wrong source area");
    std::string imageError;
    if (!VerifiedPortalEntry(imageError)) return Failure(imageError);
    if (!InstallChoiceNames(imageError))
        return Failure("client choice labels unavailable: " + imageError);
    auto pending = std::make_shared<Pending>();
    pending->id = id;
    pending->fingerprint = fingerprint;
    pending->expectedEpoch = epoch;
    pending->playerId = player->dwUnitId;
    pending->triggerJob = to;
    pending->triggerSource = from;
    pending->zoneJob = zone;
    if (!ReservePortalNonce(id, fingerprint, {{"ok", false}, {"status", "unconfirmed"},
            {"request_id", id}})) return Failure("trigger nonce capacity reached");
    RememberOwned(pending);
    json receipt = Submit(pending);
    {
        std::lock_guard<std::mutex> lock(mutex);
        if (pending->completed) {
            if (!pending->result.is_null())
                portalReceipts.at(id).second = std::move(pending->result);
        } else portalReceipts.at(id).second = receipt;
    }
    return receipt;
}
json InteractRoguelikePortal(const json& args) {
    std::string id, epoch;
    if (args.size() != 4 || !PortalNonce(args, id, epoch))
        return Failure("request_id, current expected_epoch, from_level and object_id required");
    int64_t from, objectId;
    if (!args.contains("from_level") || !args.contains("object_id") ||
        !Integer(args["from_level"], 1, 254, from) ||
        (from != 1 && from != 20 && !IsRunArenaLevel(static_cast<int>(from))) ||
        !Integer(args["object_id"], 0, UINT32_MAX, objectId))
        return Failure("invalid source level or portal object ID");
    const std::string fingerprint = "roguelike-interact:" + args.dump();
    json cached = Cached(id, fingerprint);
    if (!cached.is_null()) return cached;
    cached = PortalCache(id, fingerprint);
    if (!cached.is_null()) return cached;
    UnitAny* player = D2CLIENT_GetPlayerUnit();
    if (!PortalArea(player, static_cast<int>(from))) return Failure("wrong source area");
    UnitAny* object = D2CLIENT_FindServerSideUnit(static_cast<DWORD>(objectId), UNIT_OBJECT);
    if (!object || object->dwType != UNIT_OBJECT || object->dwUnitId != objectId ||
        object->dwTxtFileNo != 60 || !object->pObjectPath ||
        !object->pObjectPath->pRoom1 || !object->pObjectPath->pRoom1->pRoom2 ||
        !object->pObjectPath->pRoom1->pRoom2->pLevel ||
        object->pObjectPath->pRoom1->pRoom2->pLevel->dwLevelNo != from)
        return Failure("portal object 60 is not present in the source area");
    if (D2COMMON_GetUnitDistance(player, object) >= 9)
        return Failure("portal is not within interaction range");
    const int destination = CreatedDestination(
        static_cast<DWORD>(objectId), static_cast<int>(from), epoch);
    if (!destination || !TargetUnused(player, destination))
        return Failure("portal destination is not a fresh owned world");
    json receipt = {{"ok", false}, {"status", "unconfirmed"}, {"request_id", id},
        {"object_id", objectId}};
    if (!ReservePortalNonce(id, fingerprint, receipt))
        return Failure("portal interaction nonce capacity reached");
    // Let the normal server packet hook perform the selected transition on
    // the game thread; dispatching originalClick here advances run state
    // before the player has actually changed areas.
    BYTE packet[9] = {0x13, UNIT_OBJECT, 0, 0, 0};
    const DWORD objectNumber = static_cast<DWORD>(objectId);
    memcpy(packet + 5, &objectNumber, sizeof(objectNumber));
    if (D2NET_SendPacket(sizeof(packet), 1, packet))
        receipt = {{"ok", true}, {"status", "requested"}, {"request_id", id},
            {"object_id", objectId}, {"from_level", from},
            {"destination_level", destination}};
    {
        std::lock_guard<std::mutex> lock(mutex);
        portalReceipts.at(id).second = receipt;
    }
    return receipt;
}
// Submit one owned-item packet; the server hook authenticates and consumes it.
json UseRunItem(const json& args, const char code[4], bool allowBelt,
    const char* operation, const char* label) {
    std::string id, epoch;
    if (!args.is_object() || args.size() != 4 || !PortalNonce(args, id, epoch))
        return Failure("request_id, expected_epoch, from_level and item_id required");
    int64_t from, itemId;
    if (!args.contains("from_level") || !args.contains("item_id") ||
        !Integer(args["from_level"], 13, 254, from) ||
        !Integer(args["item_id"], 1, UINT32_MAX, itemId))
        return Failure("invalid run area or item ID");
    const std::string fingerprint = std::string("roguelike-use-") +
        operation + ":" + args.dump();
    json cached = Cached(id, fingerprint);
    if (!cached.is_null()) return cached;
    cached = PortalCache(id, fingerprint);
    if (!cached.is_null()) return cached;
    UnitAny* player = D2CLIENT_GetPlayerUnit();
    if (!PortalArea(player, static_cast<int>(from)) ||
        !Readable(player->pInventory, sizeof(Inventory)) ||
        !Readable(player->pPath, sizeof(Path)) ||
        player->pInventory->pOwner != player)
        return Failure("run player or inventory unavailable in source area");
    UnitAny* item = D2CLIENT_FindServerSideUnit(static_cast<DWORD>(itemId), UNIT_ITEM);
    if (!item || item->dwType != UNIT_ITEM || item->dwUnitId != itemId ||
        !Readable(item->pItemData, sizeof(ItemData)) ||
        !OwnedRunItemLocation(player, item, allowBelt) ||
        player->pInventory->pCursorItem)
        return Failure(allowBelt ?
            std::string(label) + " is not owned in inventory or belt" :
            std::string(label) + " is not owned in inventory");
    const bool beltItem = item->dwMode == ITEM_MODE_IN_BELT &&
        item->pItemData->NodePage == NODEPAGE_BELTSLOTS;
    const ItemsTxt* text = D2COMMON_GetItemText(item->dwTxtFileNo);
    const bool codeMatches = Readable(text, sizeof(ItemsTxt)) &&
        (code ? (!memcmp(text->szCode, code, 3) &&
                 (text->szCode[3] == ' ' || text->szCode[3] == '\0')) :
                (allowBelt ?
                    RoguelikeAura::FindByCode(text->szCode) != nullptr :
                    RoguelikeUber::TicketForCode(text->szCode) ||
                    RoguelikeLoot::RerollEffectForCode(text->szCode) !=
                        RoguelikeLoot::RerollEffect::None));
    if (!codeMatches) return Failure(std::string("item is not a ") + label);
    json receipt = {{"ok", false}, {"status", "unconfirmed"},
        {"request_id", id}, {"item_id", itemId}};
    if (!ReservePortalNonce(id, fingerprint, receipt))
        return Failure("item-use nonce capacity reached");
    BYTE packet[13] = {};
    packet[0] = beltItem ? 0x26 : 0x20;
    const DWORD ownedId = static_cast<DWORD>(itemId);
    memcpy(packet + 1, &ownedId, sizeof(ownedId));
    if (!beltItem) {
        const DWORD x = player->pPath->xPos, y = player->pPath->yPos;
        memcpy(packet + 5, &x, sizeof(x));
        memcpy(packet + 9, &y, sizeof(y));
    }
    if (D2NET_SendPacket(sizeof(packet), 1, packet))
        receipt = {{"ok", true}, {"status", "requested"},
            {"request_id", id}, {"item_id", itemId}, {"from_level", from}};
    {
        std::lock_guard<std::mutex> lock(mutex);
        portalReceipts.at(id).second = receipt;
    }
    return receipt;
}
json UseRoguelikeScroll(const json& args) {
    return UseRunItem(args, nullptr, false, "scroll", "Portal Reroll consumable");
}
json UseRoguelikeAura(const json& args) {
    return UseRunItem(args, nullptr, true, "aura", "Aura Elixir");
}
json InteractOwnedContainer(const json& args, Pending::ZoneKind kind) {
    std::string id, epoch;
    if (!args.is_object() || args.size() != 4 || !PortalNonce(args, id, epoch))
        return Failure("request_id, expected_epoch, from_level and object_id required");
    int64_t from, objectId;
    if (!args.contains("from_level") || !args.contains("object_id") ||
        !Integer(args["from_level"], 13, 254, from) ||
        !Integer(args["object_id"], 1, UINT32_MAX, objectId))
        return Failure("invalid run area or container ID");
    const char* prefix = kind == Pending::ZoneKind::Armory ? "armory-rack:" :
        kind == Pending::ZoneKind::Boss ? "ancients-altar:" :
        kind == Pending::ZoneKind::Imbue ? "imbue-altar:" :
        kind == Pending::ZoneKind::Malus ? "malus:" :
        kind == Pending::ZoneKind::EvilUrns ? "evil-urn:" : "roguelike-open-chest:";
    const std::string fingerprint = prefix + args.dump();
    json cached = Cached(id, fingerprint);
    if (!cached.is_null()) return cached;
    cached = PortalCache(id, fingerprint);
    if (!cached.is_null()) return cached;
    UnitAny* player = D2CLIENT_GetPlayerUnit();
    if (!PortalArea(player, static_cast<int>(from)))
        return Failure("container is not in the current run area");
    // This RPC runs on the client thread; MatchesContext requires the server
    // callback's player pointer. Bind to its active run by ID and epoch here.
    if (!runGame.load(std::memory_order_acquire) ||
        !Readable(runPlayer, sizeof(UnitAny)) ||
        runPlayer->dwUnitId != player->dwUnitId || runEpoch != epoch ||
        runStage.load(std::memory_order_acquire) != from ||
        runCleared[from] == (kind == Pending::ZoneKind::Boss) || !runError.empty())
        return Failure("inactive run container");
    const auto& zone = zoneSlots[from];
    DWORD expectedClass = 397;
    if (kind == Pending::ZoneKind::Boss) {
        if (from != 168 || zone.kind != kind || zone.selectedClassId != 989 || runEncounters[from] != 2)
            return Failure("not an active Uber Ancients encounter");
        UnitAny* altar = D2CLIENT_FindServerSideUnit(static_cast<DWORD>(objectId), UNIT_OBJECT);
        if (!Readable(altar, sizeof(UnitAny)) || altar->dwTxtFileNo < 589 || altar->dwTxtFileNo > 592)
            return Failure("target is not an Ancient statue or the Altar of the Damned");
        expectedClass = altar->dwTxtFileNo;
    } else if (kind == Pending::ZoneKind::Armory) {
        const auto& ids = zone.armoryRackIds;
        auto found = std::find(ids.begin(), ids.end(), static_cast<DWORD>(objectId));
        if (zone.kind != Pending::ZoneKind::Armory || found == ids.end())
            return Failure("rack does not belong to the current Armory");
        expectedClass = ArmoryRackClass(static_cast<unsigned>(found - ids.begin()));
    } else if (kind == Pending::ZoneKind::Imbue) {
        if (zone.kind != kind || zone.imbueAltarIds[0] != objectId || zone.imbueSpent)
            return Failure("altar is spent or does not belong to the current Hellforge zone");
        expectedClass = kImbueAltarClass;
    } else if (kind == Pending::ZoneKind::Malus) {
        if (zone.kind != kind || zone.malusIds[0] != objectId || zone.malusClaimed)
            return Failure("stand is spent or does not belong to the current Malus zone");
        expectedClass = kMalusClass;
    } else if (kind == Pending::ZoneKind::EvilUrns) {
        const auto& ids = zone.urnIds;
        auto found = std::find(ids.begin(), ids.end(), static_cast<DWORD>(objectId));
        if (zone.kind != kind || found == ids.end() || zone.urnOpened[found - ids.begin()])
            return Failure("urn is spent or does not belong to the current Evil Urns zone");
        expectedClass = kEvilUrnClass;
    } else if ((zone.kind != Pending::ZoneKind::Chest && zone.kind != Pending::ZoneKind::Shrine) ||
        std::find(runChestIds[from].begin(), runChestIds[from].end(),
            static_cast<DWORD>(objectId)) == runChestIds[from].end())
        return Failure("chest does not belong to this active run");
    UnitAny* object = D2CLIENT_FindServerSideUnit(static_cast<DWORD>(objectId), UNIT_OBJECT);
    if (!object || object->dwType != UNIT_OBJECT || object->dwUnitId != objectId ||
        object->dwTxtFileNo != expectedClass || object->dwMode != 0 ||
        !Readable(object->pObjectData, sizeof(ObjectData)) ||
        (kind == Pending::ZoneKind::Chest && object->pObjectData->ChestLocked) ||
        !Readable(object->pObjectPath, sizeof(ObjectPath)) ||
        !Readable(object->pObjectPath->pRoom1, sizeof(Room1)) ||
        !Readable(object->pObjectPath->pRoom1->pRoom2, sizeof(Room2)) ||
        !Readable(object->pObjectPath->pRoom1->pRoom2->pLevel, sizeof(Level)) ||
        object->pObjectPath->pRoom1->pRoom2->pLevel->dwLevelNo != from ||
        D2COMMON_GetUnitDistance(player, object) >= 9)
        return Failure("owned container is absent, spent, locked, or out of reach");
    json receipt = {{"ok", false}, {"status", "unconfirmed"},
        {"request_id", id}, {"object_id", objectId}};
    if (!ReservePortalNonce(id, fingerprint, receipt))
        return Failure("container nonce capacity reached");
    BYTE packet[9] = {0x13, UNIT_OBJECT, 0, 0, 0};
    const DWORD number = static_cast<DWORD>(objectId);
    memcpy(packet + 5, &number, sizeof(number));
    if (D2NET_SendPacket(sizeof(packet), 1, packet))
        receipt = {{"ok", true}, {"status", "requested"},
            {"request_id", id}, {"object_id", objectId}, {"from_level", from}};
    {
        std::lock_guard<std::mutex> lock(mutex);
        portalReceipts.at(id).second = receipt;
    }
    return receipt;
}
json InteractRoguelikeChest(const json& args) {
    return InteractOwnedContainer(args, Pending::ZoneKind::Chest);
}
json InteractImbueAltar(const json& args) {
    return InteractOwnedContainer(args, Pending::ZoneKind::Imbue);
}
json InteractAncientsAltar(const json& args) {
    return InteractOwnedContainer(args, Pending::ZoneKind::Boss);
}
json InteractMalus(const json& args) {
    return InteractOwnedContainer(args, Pending::ZoneKind::Malus);
}
json InteractArmoryRack(const json& args) {
    return InteractOwnedContainer(args, Pending::ZoneKind::Armory);
}
json InteractEvilUrn(const json& args) {
    return InteractOwnedContainer(args, Pending::ZoneKind::EvilUrns);
}
json InteractRoguelikeForge(const json& args) {
    std::string id, epoch;
    if (!args.is_object() || args.size() != 4 || !PortalNonce(args, id, epoch))
        return Failure("request_id, expected_epoch, from_level and object_id required");
    int64_t from, objectId;
    if (!args.contains("from_level") || !args.contains("object_id") ||
        !Integer(args["from_level"], 13, 254, from) ||
        !Integer(args["object_id"], 1, UINT32_MAX, objectId))
        return Failure("invalid Forge area or Tome object ID");
    const std::string fingerprint = "roguelike-open-forge:" + args.dump();
    json cached = Cached(id, fingerprint);
    if (!cached.is_null()) return cached;
    cached = PortalCache(id, fingerprint);
    if (!cached.is_null()) return cached;
    UnitAny* player = D2CLIENT_GetPlayerUnit();
    if (!PortalArea(player, static_cast<int>(from)))
        return Failure("Forge Tome is not in the current run area");
    if (!runGame.load(std::memory_order_acquire) ||
        !Readable(runPlayer, sizeof(UnitAny)) ||
        runPlayer->dwUnitId != player->dwUnitId || runEpoch != epoch ||
        runStage.load(std::memory_order_acquire) != from ||
        zoneSlots[from].kind != Pending::ZoneKind::Forge ||
        !zoneSlots[from].forgeCount || zoneSlots[from].forgeCount > 3 ||
        zoneSlots[from].forgeSelection >= 0 ||
        zoneSlots[from].forgeTokenDropped || !runCleared[from] ||
        !runError.empty() ||
        std::find(zoneSlots[from].forgeObjectIds.begin(),
            zoneSlots[from].forgeObjectIds.begin() +
                zoneSlots[from].forgeCount,
            static_cast<DWORD>(objectId)) ==
            zoneSlots[from].forgeObjectIds.begin() +
                zoneSlots[from].forgeCount)
        return Failure("Lam Esen Tome does not belong to this active Forge");
    UnitAny* object = D2CLIENT_FindServerSideUnit(
        static_cast<DWORD>(objectId), UNIT_OBJECT);
    if (!object || object->dwType != UNIT_OBJECT ||
        object->dwUnitId != objectId || object->dwTxtFileNo != 193 ||
        object->dwMode != 0 ||
        !Readable(object->pObjectData, sizeof(ObjectData)) ||
        !Readable(object->pObjectData->pTxt, sizeof(ObjectTxt)) ||
        object->pObjectData->pTxt->nOperateFn != 28 ||
        !Readable(object->pObjectPath, sizeof(ObjectPath)) ||
        !Readable(object->pObjectPath->pRoom1, sizeof(Room1)) ||
        !Readable(object->pObjectPath->pRoom1->pRoom2, sizeof(Room2)) ||
        !Readable(object->pObjectPath->pRoom1->pRoom2->pLevel, sizeof(Level)) ||
        object->pObjectPath->pRoom1->pRoom2->pLevel->dwLevelNo != from ||
        D2COMMON_GetUnitDistance(player, object) >= 9)
        return Failure("owned Lam Esen Tome is invalid or out of reach");
    json receipt = {{"ok", true}, {"status", "requested"},
        {"request_id", id}, {"expected_epoch", epoch},
        {"object_id", objectId}, {"from_level", from}};
    if (!ReservePortalNonce(id, fingerprint, receipt))
        return Failure("Forge interaction nonce capacity reached");
    BYTE packet[9] = {0x13, UNIT_OBJECT, 0, 0, 0};
    const DWORD number = static_cast<DWORD>(objectId);
    memcpy(packet + 5, &number, sizeof(number));
    if (!D2NET_SendPacket(sizeof(packet), 1, packet)) {
        receipt = Failure("Forge interaction packet was rejected");
        std::lock_guard<std::mutex> lock(mutex);
        portalReceipts.at(id).second = receipt;
        return receipt;
    }
    {
        std::lock_guard<std::mutex> lock(mutex);
        receipt = portalReceipts.at(id).second;
    }
    return receipt;
}
json SelectRoguelikeTrigger(const json& args) {
    std::string id, epoch;
    if (!args.is_object() || args.size() != 4 || !PortalNonce(args, id, epoch))
        return Failure("request_id, expected_epoch, from_level and object_id required");
    int64_t from, objectId;
    if (!args.contains("from_level") || !args.contains("object_id") ||
        !Integer(args["from_level"], 1, 254, from) ||
        (from != 1 && from != 20 && !IsRunArenaLevel(static_cast<int>(from))) ||
        !Integer(args["object_id"], 0, UINT32_MAX, objectId))
        return Failure("invalid arena or object ID");
    const std::string fingerprint = "roguelike-select:" + args.dump();
    json cached = Cached(id, fingerprint);
    if (!cached.is_null()) return cached;
    cached = PortalCache(id, fingerprint);
    if (!cached.is_null()) return cached;
    UnitAny* player = D2CLIENT_GetPlayerUnit();
    if (!PortalArea(player, static_cast<int>(from))) return Failure("wrong source area");
    UnitAny* object = D2CLIENT_FindServerSideUnit(static_cast<DWORD>(objectId), UNIT_OBJECT);
    if (!object || object->dwType != UNIT_OBJECT || object->dwUnitId != objectId ||
        object->dwTxtFileNo != 60 || !object->pObjectPath ||
        !object->pObjectPath->pRoom1 || !object->pObjectPath->pRoom1->pRoom2 ||
        !object->pObjectPath->pRoom1->pRoom2->pLevel ||
        object->pObjectPath->pRoom1->pRoom2->pLevel->dwLevelNo != from)
        return Failure("choice object absent in source arena");
    if (D2COMMON_GetUnitDistance(player, object) >= 9)
        return Failure("choice object is outside interaction range");
    const int destination = CreatedTriggerDestination(static_cast<DWORD>(objectId),
        static_cast<int>(from), epoch);
    if (!destination || !TargetAvailable(player, destination) ||
        (from == 1 && runUsedAreas[destination]))
        return Failure("choice destination is not available for this run");
    json receipt = {{"ok", false}, {"status", "unconfirmed"}, {"request_id", id},
        {"object_id", objectId}};
    if (!ReservePortalNonce(id, fingerprint, receipt))
        return Failure("selection nonce capacity reached");
    BYTE packet[9] = {0x13, UNIT_OBJECT, 0, 0, 0};
    const DWORD number = static_cast<DWORD>(objectId);
    memcpy(packet + 5, &number, sizeof(number));
    if (D2NET_SendPacket(sizeof(packet), 1, packet))
        receipt = {{"ok", true}, {"status", "requested"}, {"request_id", id},
            {"object_id", objectId}, {"destination_level", destination}};
    {
        std::lock_guard<std::mutex> lock(mutex);
        portalReceipts.at(id).second = receipt;
    }
    return receipt;
}
json HireRoguelikeMerc(const json& args) {
    std::string id, epoch;
    if (!args.is_object() || args.size() != 4 || !PortalNonce(args, id, epoch) ||
        !args.contains("npc_id") || !args.contains("merc_name"))
        return Failure("request_id, expected_epoch, npc_id and observed merc_name required");
    int64_t npcId, mercName;
    if (!Integer(args["npc_id"], 1, UINT32_MAX, npcId) ||
        !Integer(args["merc_name"], 1, UINT16_MAX, mercName))
        return Failure("invalid Kashya NPC or mercenary name ID");
    const std::string fingerprint = "roguelike-hire:" + args.dump();
    json cached = Cached(id, fingerprint);
    if (!cached.is_null()) return cached;
    cached = PortalCache(id, fingerprint);
    if (!cached.is_null()) return cached;
    UnitAny* player = D2CLIENT_GetPlayerUnit();
    if (!player || !player->pPath || !player->pPath->pRoom1 ||
        !player->pPath->pRoom1->pRoom2 || !player->pPath->pRoom1->pRoom2->pLevel)
        return Failure("player market area unavailable");
    const int area = player->pPath->pRoom1->pRoom2->pLevel->dwLevelNo;
    if (area >= 255 || runGame.load(std::memory_order_acquire) == nullptr ||
        runEpoch != epoch || runStage.load(std::memory_order_acquire) != area ||
        zoneSlots[area].kind != Pending::ZoneKind::Merchant || !runCleared[area])
        return Failure("not in an active cleared run market");
    UnitAny* npc = D2CLIENT_GetCurrentInteractingNPC();
    if (!npc || npc->dwUnitId != npcId || npc->dwType != UNIT_MONSTER ||
        npc->dwTxtFileNo != 150 || !D2CLIENT_GetUIState(UI_NPCMENU) ||
        D2CLIENT_GetUIState(UI_NPCSHOP) ||
        D2CLIENT_FindServerSideUnit(static_cast<DWORD>(npcId), UNIT_MONSTER) != npc ||
        D2COMMON_GetUnitDistance(player, npc) >= 9)
        return Failure("specified Kashya menu is not active and in reach");
    {
        std::lock_guard<std::mutex> lock(mutex);
        if (observedHireNames.epoch != epoch ||
            observedHireNames.area != area ||
            observedHireNames.playerId != player->dwUnitId ||
            std::find(observedHireNames.available.begin(),
                observedHireNames.available.end(), static_cast<WORD>(mercName)) ==
                observedHireNames.available.end())
            return Failure("mercenary name was not observed available on this server market");
    }
    json receipt = {{"ok", false}, {"status", "unconfirmed"}, {"request_id", id}};
    if (!ReservePortalNonce(id, fingerprint, receipt))
        return Failure("hire nonce capacity reached");
    BYTE packet[9] = {0x36};
    const DWORD npcNumber = static_cast<DWORD>(npcId);
    const WORD nameNumber = static_cast<WORD>(mercName);
    memcpy(packet + 1, &npcNumber, sizeof(npcNumber));
    memcpy(packet + 5, &nameNumber, sizeof(nameNumber));
    if (D2NET_SendPacket(sizeof(packet), 0, packet))
        receipt = {{"ok", true}, {"status", "requested"}, {"request_id", id},
            {"npc_id", npcId}, {"merc_name", mercName}};
    {
        std::lock_guard<std::mutex> lock(mutex);
        portalReceipts.at(id).second = receipt;
    }
    return receipt;
}
json InteractEventShrine(const json& args) {
    std::string id, epoch;
    if (!args.is_object() || args.size() != 3 || !PortalNonce(args, id, epoch) ||
        !args.contains("object_id"))
        return Failure("request_id, expected_epoch and owned shrine object_id required");
    int64_t objectId;
    if (!Integer(args["object_id"], 0, UINT32_MAX, objectId))
        return Failure("invalid shrine object ID");
    const std::string fingerprint = "roguelike-shrine:" + args.dump();
    json cached = PortalCache(id, fingerprint);
    if (!cached.is_null()) return cached;
    UnitAny* player = D2CLIENT_GetPlayerUnit();
    if (!player || !player->pPath || !player->pPath->pRoom1 ||
        !player->pPath->pRoom1->pRoom2 ||
        !player->pPath->pRoom1->pRoom2->pLevel)
        return Failure("player area unavailable");
    const DWORD area = player->pPath->pRoom1->pRoom2->pLevel->dwLevelNo;
    if (area >= 255 || runGame.load(std::memory_order_acquire) == nullptr ||
        runEpoch != epoch || runStage.load(std::memory_order_acquire) != area ||
        std::find(runShrineIds[area].begin(), runShrineIds[area].end(),
            static_cast<DWORD>(objectId)) == runShrineIds[area].end())
        return Failure("shrine is not owned by the current cleared event zone");
    UnitAny* object = D2CLIENT_FindServerSideUnit(static_cast<DWORD>(objectId), UNIT_OBJECT);
    if (!object || object->dwType != UNIT_OBJECT || object->dwUnitId != objectId ||
        (object->dwTxtFileNo != 2 && object->dwTxtFileNo != kSanctuaryWellClass) ||
        !object->pObjectData || !object->pObjectPath ||
        !object->pObjectPath->pRoom1 || !object->pObjectPath->pRoom1->pRoom2 ||
        !object->pObjectPath->pRoom1->pRoom2->pLevel ||
        object->pObjectPath->pRoom1->pRoom2->pLevel->dwLevelNo != area ||
        D2COMMON_GetUnitDistance(player, object) >= 9)
        return Failure("owned shrine is absent or outside interaction range");
    json receipt = {{"ok", false}, {"status", "unconfirmed"}, {"request_id", id},
        {"object_id", objectId}};
    if (!ReservePortalNonce(id, fingerprint, receipt))
        return Failure("shrine interaction nonce capacity reached");
    BYTE packet[9] = {0x13, UNIT_OBJECT, 0, 0, 0};
    const DWORD number = static_cast<DWORD>(objectId);
    memcpy(packet + 5, &number, sizeof(number));
    if (D2NET_SendPacket(sizeof(packet), 1, packet))
        receipt = {{"ok", true}, {"status", "requested"},
            {"request_id", id}, {"object_id", objectId}};
    {
        std::lock_guard<std::mutex> lock(mutex);
        portalReceipts.at(id).second = receipt;
    }
    return receipt;
}
json RetireRoguelikePortals(const json& args) {
    std::string id, epoch;
    if (!args.is_object() || args.size() != 4 || !PortalNonce(args, id, epoch) ||
        !args.contains("from_level") || !args.contains("commit") ||
        !args["commit"].is_boolean())
        return Failure("request_id, expected_epoch, source and boolean commit required");
    int64_t from;
    if (!Integer(args["from_level"], 1, 254, from) ||
        (from != 1 && from != 20 && !IsRunArenaLevel(static_cast<int>(from))))
        return Failure("retirement source is not an approved arena or town entrance");
    const std::string fingerprint = "roguelike-retire:" + args.dump();
    json cached = Cached(id, fingerprint);
    if (!cached.is_null()) return cached;
    cached = PortalCache(id, fingerprint);
    if (!cached.is_null()) return cached;
    UnitAny* player = D2CLIENT_GetPlayerUnit();
    if (!player || player->dwType != UNIT_PLAYER)
        return Failure("player unavailable");
    auto pending = std::make_shared<Pending>();
    pending->id = id;
    pending->fingerprint = fingerprint;
    pending->expectedEpoch = epoch;
    pending->playerId = player->dwUnitId;
    pending->retireFrom = static_cast<int>(from);
    pending->retireJob = true;
    pending->retireCommit = args["commit"].get<bool>();
    if (!ReservePortalNonce(id, fingerprint, {{"ok", false}, {"status", "unconfirmed"},
            {"request_id", id}})) return Failure("retire nonce capacity reached");
    json receipt = Submit(pending);
    {
        std::lock_guard<std::mutex> lock(mutex);
        if (pending->completed) {
            if (!pending->result.is_null())
                portalReceipts.at(id).second = std::move(pending->result);
        } else portalReceipts.at(id).second = receipt;
    }
    return receipt;
}
json RequestEnemies(const json& args) { return EnemyRequest(args, ServerMonsters::Operation::Spawn); }
json InspectEnemies(const json& args) { return EnemyRequest(args, ServerMonsters::Operation::Inspect); }
json InspectArea(const json& args) { return EnemyRequest(args, ServerMonsters::Operation::Area); }
json Observe(const json& args) { return EnemyRequest(args, ServerMonsters::Operation::Observe); }
json AwaitObservation(const json& args, int timeoutMs) {
    if (!args.is_object() || !args.contains("request_id") || !args["request_id"].is_string() ||
        timeoutMs < 0) return Failure("invalid observation wait");
    const std::string id = args["request_id"].get<std::string>();
    const std::string fingerprint = "observation:" + args.dump();
    std::unique_lock<std::mutex> lock(mutex);
    std::shared_ptr<Pending> pending;
    for (const auto& value : requests) if (value->id == id) {
        pending = value;
        break;
    }
    if (!pending || pending->fingerprint != fingerprint || !pending->monsterJob ||
        pending->monsterJob->operation != ServerMonsters::Operation::Observe)
        return {{"ok", false}, {"code", "unknown_request"},
            {"error", "correlated observation request unavailable"}, {"request_id", id}};
    if (!completedRequest.wait_for(lock, std::chrono::milliseconds(timeoutMs),
            [&pending] { return pending->completed; }))
        return {{"ok", false}, {"code", "observation_pending"}, {"status", "pending"},
            {"request_id", id}, {"stage", pending->running ? "executing" : "queued"}};
    return pending->result;
}
json StartTrace(const json& args) { return TraceRequest(args); }
json Result(const json& args) {
    if (!args.is_object() || !args.contains("request_id") || !args["request_id"].is_string()) return Failure("request_id is required");
    std::string id = args["request_id"].get<std::string>();
    std::lock_guard<std::mutex> lock(mutex);
    for (const auto& pending : requests) if (pending->id == id) {
        if (!pending->completed)
            return {{"ok", true}, {"status", "pending"}, {"request_id", id},
                {"stage", pending->running ? "executing" : "queued"}};
        if (!pending->portalJob && !pending->triggerJob && !pending->zoneJob && !pending->retireJob) return pending->result;
        break;
    }
    auto portal = portalReceipts.find(id);
    if (portal != portalReceipts.end()) return portal->second.second;
    return {{"ok", false}, {"code", "unknown_request"}, {"error", "unknown server spawn request"}};
}

bool GheedOffer(UnitAny* npc, UnitAny* item) {
    return Readable(npc, sizeof(UnitAny)) && npc->dwType == UNIT_MONSTER &&
        npc->dwTxtFileNo == RoguelikeGheed::kVendor &&
        Readable(item, sizeof(UnitAny)) && item->dwType == UNIT_ITEM &&
        gheedQuotes.Find(item->dwUnitId) >= 0;
}

int MerchantStorePage(UnitAny* player, UnitAny* npc, UnitAny* item) {
    if (!originalMarketStorePage ||
        !Readable(player, sizeof(UnitAny)) || player->dwType != UNIT_PLAYER ||
        !Readable(npc, sizeof(UnitAny)) || npc->dwType != UNIT_MONSTER ||
        !Readable(item, sizeof(UnitAny)) || item->dwType != UNIT_ITEM)
        return -1;
    MerchantQuality::Merchant role{};
    const bool knownRole = MarketMerchantRole(npc->dwTxtFileNo, role);
    ScopedMarketStock context(player, npc);
    if (knownRole && IsCustomMarketRole(role) &&
        (!stockMarketPlayer || !stockMarketNpc ||
         !stockMarketBases || !stockMarketTypes))
        return -1;
    return static_cast<int>(MarketStorePageHook(item));
}

}
