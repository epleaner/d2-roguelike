#define _DEFINE_PTRS
#include "BH.h"
#include "D2Version.h"
#include "D2Intercepts.h"
#include "D2Helpers.h"
#include "D2Ptrs.h"
#include "GameCallQueue.h"
#include "LabProfile.h"
#include "McpServer.h"
#include "ObservationTelemetry.h"
#include "CombatTelemetry.h"
#include "RoguelikeDepthMagic.h"

#include <cstring>
#include <cwchar>
#include <cstdint>
#include "Modules/Item/Item.h"
#include "Modules/Item/ItemDisplay.h"
#include "Modules/MapNotify/MapNotify.h"
#include "Modules/GameSettings/GameSettings.h"
#include "Modules/ScreenInfo/ScreenInfo.h"
#include "Modules/StashExport/StashExport.h"
#include "D2Handlers.h"

void DrawClientDisplay();
static Item* itemObj;
MonstersRemainingState g_monstersRemaining;
static bool inGame;
static bool refreshGround;
static DWORD startTime, startXp;
static double startProgress;

string BH::path;
HINSTANCE BH::instance = nullptr;
ModuleManager* BH::moduleManager = nullptr;
Config* BH::lootFilter = nullptr;
Drawing::UI* BH::settingsUI = nullptr;
Drawing::StatsDisplay* BH::statsDisplay = nullptr;
bool BH::initialized = false;
bool BH::cGuardLoaded = false;
WNDPROC BH::OldWNDPROC = nullptr;
Patch* BH::oogDraw = nullptr;
BHApp App;

namespace ServerSpawns { unsigned TooltipRunDepth(); }
#include "RoguelikeImbuePanel.inc"
namespace {
    Patch* gameLoop = nullptr;
    Patch* runConsumableName = nullptr;
    Patch* imbuePanelDraw = nullptr;
    constexpr BYTE kImbueDrawSite[] = { 0x5E, 0x5B, 0x59, 0xC2, 0x04, 0x00 };
    Patch* normalTomeAffix = nullptr;
    void* originalTomeAffix = nullptr;
    constexpr BYTE kTomeAffixSite[] = { 0xE8, 0xDA, 0xFC, 0xFF, 0xFF };
    bool __stdcall SkipNormalTomeAffix(UnitAny* item) {
        if (!item || item->dwType != UNIT_ITEM || !item->pItemData) return false;
        const ItemsTxt* text = D2COMMON_GetItemText(item->dwTxtFileNo);
        if (!text) return false;
        return RoguelikeDepthMagic::TomeIdentity(
            item->pItemData->dwQuality, text->szCode);
    }
    void __declspec(naked) NormalTomeAffixIntercept() {
        __asm {
            push esi
            call SkipNormalTomeAffix
            test eax, eax
            jz stock
            mov eax, 1
            ret 4
        stock:
            jmp dword ptr [originalTomeAffix]
        }
    }
    bool startupApproved = false;

    // Pin the S14 Patch #2 client/GUI images; D2Client is unchanged from S13,
    // while the D2Win hook bytes were verified in the changed S14 image.
    constexpr BYTE kGameLoopSite[] = { 0x83, 0xEC, 0x20, 0x89, 0x4C, 0x24, 0x0C };
    constexpr BYTE kOogDrawSite[] = { 0x8B, 0x76, 0x3C, 0x85, 0xF6 };
    // Share the inventory-name callsite with the Item module so filtered
    // names are built before adding run-specific lines.
    constexpr BYTE kRunNameSite[] = { 0x8A, 0x85, 0x2A, 0x01, 0x00, 0x00 };
    void __stdcall AppendDepthTooltip(UnitAny* item, wchar_t* out, unsigned capacity);
    void AddDepthNameLines(UnitAny* item, wchar_t* name, unsigned capacity) {
        if (capacity > 4096) return;
        const size_t nameLength = wcsnlen_s(name, capacity);
        if (nameLength == capacity || capacity - nameLength < 2) return;
        wchar_t lines[1024] = {};
        const unsigned available = static_cast<unsigned>(
            std::min<size_t>(_countof(lines), capacity - nameLength));
        AppendDepthTooltip(item, lines, available);
        const size_t lineLength = wcslen(lines);
        if (!lineLength) return;
        wmemmove(name + lineLength, name, nameLength + 1);
        wmemcpy(name, lines, lineLength);
    }

    void __fastcall FixRunConsumableName(wchar_t* name, UnitAny* item, int size) {
        if (!name || !item || item->dwType != UNIT_ITEM || size < 8)
            return;
        const ItemsTxt* text = D2COMMON_GetItemText(item->dwTxtFileNo);
        if (!text || !item->pItemData) return;
        Item::ItemNamePatch(name, item, size);
        const char* code = text->szCode;
        const bool normalTome = RoguelikeDepthMagic::TomeIdentity(
            item->pItemData->dwQuality, code);
        if (!normalTome && **Var_D2CLIENT_SelectedInvItem() == item &&
            (item->pItemData->dwFlags & ITEM_IDENTIFIED))
            AddDepthNameLines(item, name, static_cast<unsigned>(size));
        const bool runConsumable =
            (code[0] == 'r' &&
             (!std::memcmp(code, "rpr", 3) || !std::memcmp(code, "rrl", 3))) ||
            (code[0] == 'q' &&
             (!std::memcmp(code, "qbs", 3) || !std::memcmp(code, "qmt", 3) ||
              !std::memcmp(code, "qsh", 3) || !std::memcmp(code, "qch", 3) ||
              !std::memcmp(code, "qeq", 3) || !std::memcmp(code, "qso", 3) ||
              !std::memcmp(code, "qun", 3) || !std::memcmp(code, "qse", 3) ||
              !std::memcmp(code, "qjw", 3) || !std::memcmp(code, "qcm", 3)));
        if ((!runConsumable && !normalTome) ||
            (code[3] != ' ' && code[3] != '\0'))
            return;
        const wchar_t* localized = GetTblEntryByIndex(text->wnamestr, TBLOFFSET_STRING);
        if (localized && *localized)
            wcsncpy_s(name, static_cast<size_t>(size < 128 ? size : 128) - 4, localized, _TRUNCATE);
        if (normalTome && **Var_D2CLIENT_SelectedInvItem() == item)
            AddDepthNameLines(item, name, static_cast<unsigned>(size));
    }

    void __declspec(naked) RunConsumableNameIntercept() {
        __asm {
            mov ecx, edi
            mov edx, ebx
            push [esp + 0x1bec]
            call FixRunConsumableName
            mov al, [ebp + 0x12a]
            ret
        }
    }


    bool MatchesSite(const char* module, DWORD rva, const BYTE* signature, size_t length) {
        HMODULE image = GetModuleHandleA(module);
        if (!image) return false;
        BYTE actual[sizeof(kGameLoopSite)];
        SIZE_T read = 0;
        return ReadProcessMemory(GetCurrentProcess(),
                                 reinterpret_cast<const BYTE*>(image) + rva,
                                 actual, length, &read) && read == length &&
               std::memcmp(actual, signature, length) == 0;
    }

    bool InstalledAt(const char* module, DWORD rva, const void* target, size_t length) {
        HMODULE image = GetModuleHandleA(module);
        if (!image) return false;
        const BYTE* address = reinterpret_cast<const BYTE*>(image) + rva;
        BYTE actual[sizeof(kGameLoopSite)];
        SIZE_T read = 0;
        if (!ReadProcessMemory(GetCurrentProcess(), address, actual, length, &read) || read != length)
            return false;
        if (actual[0] != 0xE8 ||
            *reinterpret_cast<const DWORD*>(actual + 1) !=
                static_cast<DWORD>(reinterpret_cast<uintptr_t>(target) -
                                   reinterpret_cast<uintptr_t>(address + 5)))
            return false;
        for (size_t i = 5; i < length; ++i) if (actual[i] != 0x90) return false;
        return true;
    }

    Patch* automapDraw = nullptr;

    // S14 Patch 2: reject a different UI patch set before installing any hooks.
    bool ItemSitesMatch() {
        const DWORD labels = reinterpret_cast<DWORD>(GetModuleHandleA("D2Client.dll")) + 0xFADB4;
        BYTE show[] = {0x39,0x1D,0,0,0,0}, load[] = {0x8B,0x0D,0,0,0,0};
        std::memcpy(show + 2, &labels, sizeof(labels));
        std::memcpy(load + 2, &labels, sizeof(labels));
        constexpr BYTE inventory[] = {0x8B,0x44,0x24,0x1C,0x85,0xC0};
        constexpr BYTE click[] = {0x0F,0x8D,0x89,0x03,0,0};
        const DWORD player = reinterpret_cast<DWORD>(GetModuleHandleA("D2Client.dll")) + 0x11BBFC;
        BYTE view1[] = {0x8B,0x35,0,0,0,0}, view2[] = {0x8B,0x1D,0,0,0,0};
        std::memcpy(view1 + 2, &player, sizeof(player));
        std::memcpy(view2 + 2, &player, sizeof(player));
        constexpr BYTE view3[] = {0x85,0xC0,0x8B,0x4F,0x60};
        constexpr BYTE sound[] = {0xE8,0x83,0xDB,0xFF,0xFF};
        constexpr BYTE ground[] = {0xE8,0xD1,0x6A,0xFD,0xFF};
        constexpr BYTE dropped[] = {0xE8,0x93,0x68,0xFD,0xFF};
        constexpr BYTE existing[] = {0xE8,0x03,0x87,0xFD,0xFF};
        constexpr BYTE container[] = {0xE8,0x34,0x66,0xFD,0xFF};
        constexpr BYTE automap[] = {0xE8,0x12,0xD9,0xFF,0xFF};
        return MatchesSite("D2Client.dll", 0xC3D4E, show, sizeof(show)) &&
            MatchesSite("D2Client.dll", 0xC0E9A, show, sizeof(show)) &&
            MatchesSite("D2Client.dll", 0xA6BA3, load, sizeof(load)) &&
            MatchesSite("D2Client.dll", 0x59483, inventory, sizeof(inventory)) &&
            MatchesSite("D2Client.dll", 0x5908A, click, sizeof(click)) &&
            MatchesSite("D2Client.dll", 0x953E2, view1, sizeof(view1)) &&
            MatchesSite("D2Client.dll", 0x94AB4, view2, sizeof(view2)) &&
            MatchesSite("D2Client.dll", 0x93A6F, view3, sizeof(view3)) &&
            MatchesSite("D2Client.dll", 0x84C38, sound, sizeof(sound)) &&
            MatchesSite("D2Client.dll", 0xAE0DA, ground, sizeof(ground)) &&
            MatchesSite("D2Client.dll", 0xAE0F8, dropped, sizeof(dropped)) &&
            MatchesSite("D2Client.dll", 0xAE108, existing, sizeof(existing)) &&
            MatchesSite("D2Client.dll", 0xAE117, container, sizeof(container)) &&
            MatchesSite("D2Client.dll", 0x626C9, automap, sizeof(automap));
    }

    bool IsBankedTomeTooltipItem(const ItemData* item, const ItemsTxt* base) {
        return item && base &&
            RoguelikeDepthMagic::TomeIdentity(item->dwQuality, base->szCode);
    }
    void __stdcall AppendDepthTooltip(UnitAny* item, wchar_t* out, unsigned capacity) {
        if (!item || item->dwType != UNIT_ITEM || !item->pItemData || !out ||
            !capacity || capacity > 4096) return;
        size_t length = wcsnlen_s(out, capacity);
        if (length == capacity) return;
        UnitAny* player = D2CLIENT_GetPlayerUnit();
        const ItemData* data = item->pItemData;
        const bool ownedStorage = player && player->dwType == UNIT_PLAYER &&
            player->pInventory &&
            data->pOwnerInventory == player->pInventory &&
            item->dwMode == ITEM_MODE_INV_STASH_CUBE_STORE;
        const bool carried = ownedStorage &&
            data->ItemLocation == STORAGE_INVENTORY;
        const bool inCube = ownedStorage && data->ItemLocation == STORAGE_CUBE;
        const ItemsTxt* text = carried || inCube ?
            D2COMMON_GetItemText(item->dwTxtFileNo) : nullptr;
        const bool bankedTome = IsBankedTomeTooltipItem(data, text);
        if (inCube && !bankedTome) return;
        if (bankedTome) {
            using namespace RoguelikeDepthMagic;
            const auto active = ReadTome([item](unsigned stat) {
                return D2COMMON_GetUnitStat(item, stat, 0);
            });
            FormatTomeTooltip(out, capacity, ServerSpawns::TooltipRunDepth(), active);
            return;
        }
        const bool charm = text && RoguelikeDepthMagic::LegacyCharmCode(text->szCode);
        const unsigned legacyMask = charm ?
            RoguelikeDepthMagic::LegacyCharmMask(D2COMMON_GetUnitStat(
                item, RoguelikeDepthMagic::kLegacyCharmStatId, 0)) : 0;
        unsigned depth = 0;
        bool depthLoaded = false;
        for (const auto& effect : RoguelikeDepthMagic::kEffects) {
            const bool legacyMagicFind = effect.statId == 80 && effect.charmBit == 1u;
            const bool legacyExperience = effect.statId == 85 && effect.charmBit == 2u;
            const unsigned charmMask = legacyMagicFind || legacyExperience ? legacyMask : 0u;
            if (!RoguelikeDepthMagic::Matches(effect, data->wPrefix, data->wSuffix) &&
                !(charmMask & effect.charmBit)) continue;
            if (!depthLoaded) {
                depth = ServerSpawns::TooltipRunDepth();
                depthLoaded = true;
            }
            wchar_t line[128];
            const wchar_t* format = L"+%u%% to %ls (based on run depth)";
            const int lineLength = _snwprintf_s(line, _countof(line), _TRUNCATE,
                format, RoguelikeDepthMagic::Bonus(effect, 1, depth), effect.tooltip);
            if (lineLength < 0 || wcsstr(out, line)) continue;
            const bool separator = length && out[length - 1] != L'\n';
            if (static_cast<size_t>(lineLength) + (separator ? 1 : 0) + 2 >
                capacity - length) continue;
            size_t end = length;
            if (separator) out[end++] = L'\n';
            wmemcpy(out + end, line, lineLength);
            out[end + lineLength] = L'\n';
            out[end + lineLength + 1] = 0;
            length = end + lineLength + 1;
        }
    }


}

bool BH::Startup(HINSTANCE module, VOID* reserved) {
    if (reserved) return false;
    instance = module;
    char dllPath[MAX_PATH];
    DWORD length = GetModuleFileNameA(module, dllPath, MAX_PATH);
    if (!length || length >= MAX_PATH) return false;
    path.assign(dllPath, length);
    const size_t slash = path.find_last_of("\\/");
    if (slash == string::npos) return false;
    path.resize(slash + 1);

    // Defer startup out of DllMain's loader lock. The game may still be loading
    // the DLLs when our bootstrap thread first runs; fail closed after 30 sec.
    constexpr const char* requiredModules[] = {
        "D2Client.dll", "D2Common.dll", "D2Win.dll", "D2Launch.dll",
        "D2Gfx.dll", "D2Lang.dll", "ProjectDiablo.dll"
    };
    for (int attempt = 0; attempt < 300; ++attempt) {
        bool loaded = true;
        for (const char* name : requiredModules)
            if (!GetModuleHandleA(name)) { loaded = false; break; }
        if (loaded) break;
        Sleep(100);
    }

    std::string error;
    if (!LabProfile::LoadAndVerify(error)) {
        OutputDebugStringA(("Native lab refused startup: " + error + "\n").c_str());
        return false;
    }
    if (!MatchesSite("D2Client.dll", 0x44230, kGameLoopSite, sizeof(kGameLoopSite)) ||
        !MatchesSite("D2Game.dll", 0x10561, kTomeAffixSite, sizeof(kTomeAffixSite)) ||
        !MatchesSite("D2Client.dll", 0xC3DB4, kImbueDrawSite, sizeof(kImbueDrawSite)) ||
        !MatchesSite("D2Client.dll", 0x92366, kRunNameSite, sizeof(kRunNameSite)) ||
        !MatchesSite("D2Win.dll", 0x18911, kOogDrawSite, sizeof(kOogDrawSite))) {
        OutputDebugStringA("Native lab refused unrecognized hook bytes\n");
        return false;
    }

    if (!ItemSitesMatch()) {
        OutputDebugStringA("Native lab refused unrecognized item display hooks\n");
        return false;
    }

    // Hashes and executable sites have passed. Pin this DLL for the
    // process lifetime: an external FreeLibrary must not unload active hooks.
    HMODULE pinned = nullptr;
    if (!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_PIN |
                            GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
                            reinterpret_cast<LPCSTR>(&BH::Initialize), &pinned)) return false;
    startupApproved = true;
    Initialize();
    return initialized;
}

void BH::Initialize() {
    if (!startupApproved || initialized) return;
    // Patch::Install selects offsets using this ID; the checked game is 1.13c.
    // Avoid D2Version::Init's relative Game.exe lookup and exit(0) fallback.
    D2Version::versionID = VERSION_113c;
    moduleManager = new ModuleManager();
    App.jsonFile = path + "BH.json";
    App.config = new Config("BH.json");
    App.config->LoadConfig();
    lootFilter = new Config("loot.filter");
    LoadLootFilter();
    CheckForD2GL();
    CheckForPD2();
    itemObj = new Item();
    new MapNotify();
    new GameSettings();
    new ScreenInfo();
    new StashExport();
    automapDraw = new Patch(Jump, D2CLIENT, {0x626C9, 0x73469}, reinterpret_cast<int>(GameAutomapDraw_Interception), 5);
    gameLoop = new Patch(Call, D2CLIENT, { 0x44230, 0x45280 },
                         reinterpret_cast<int>(GameLoop_Interception), sizeof(kGameLoopSite));
    oogDraw = new Patch(Call, D2WIN, { 0x18911, 0xEC61 },
                        reinterpret_cast<int>(OOGDraw_Interception), sizeof(kOogDrawSite));
    imbuePanelDraw = new Patch(Call, D2CLIENT, { 0xC3DB4, 0x1D7B4 },
        reinterpret_cast<int>(RoguelikeImbuePanel::DrawIntercept), sizeof(kImbueDrawSite));
    runConsumableName = new Patch(Call, D2CLIENT, { 0x92366, 0x96736 },
        reinterpret_cast<int>(RunConsumableNameIntercept), sizeof(kRunNameSite));
    originalTomeAffix = reinterpret_cast<BYTE*>(GetModuleHandleA("D2Game.dll")) + 0x10240;
    normalTomeAffix = new Patch(Call, D2GAME, { 0x10561, 0x10561 },
        reinterpret_cast<int>(NormalTomeAffixIntercept), sizeof(kTomeAffixSite));
    if (!gameLoop->Install() ||
        !InstalledAt("D2Client.dll", 0x44230,
                     reinterpret_cast<const void*>(GameLoop_Interception), sizeof(kGameLoopSite)) ||
        !oogDraw->Install() ||
        !InstalledAt("D2Win.dll", 0x18911,
                     reinterpret_cast<const void*>(OOGDraw_Interception), sizeof(kOogDrawSite)) ||
        !runConsumableName->Install() ||
        !InstalledAt("D2Client.dll", 0x92366,
                     reinterpret_cast<const void*>(RunConsumableNameIntercept), sizeof(kRunNameSite)) ||
        !imbuePanelDraw->Install() ||
        !InstalledAt("D2Client.dll", 0xC3DB4,
                     reinterpret_cast<const void*>(RoguelikeImbuePanel::DrawIntercept), sizeof(kImbueDrawSite)) ||
        !normalTomeAffix->Install() ||
        !InstalledAt("D2Game.dll", 0x10561,
                     reinterpret_cast<const void*>(NormalTomeAffixIntercept), sizeof(kTomeAffixSite))) {
        normalTomeAffix->Remove();
        imbuePanelDraw->Remove();
        runConsumableName->Remove();
        oogDraw->Remove();
        gameLoop->Remove();
        startupApproved = false;
        OutputDebugStringA("Native lab could not install checked engine hooks\n");
        return;
    }
    moduleManager->LoadModules();
    automapDraw->Install();
    initialized = true;
}

bool BH::Shutdown() {
    if (!initialized) return true;
    // Only an explicit call outside loader lock may perform this shutdown.
    if (OldWNDPROC && reinterpret_cast<WNDPROC>(GetWindowLongPtr(D2GFX_GetHwnd(), GWLP_WNDPROC)) == GameWindowEvent)
        SetWindowLongPtr(D2GFX_GetHwnd(), GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(OldWNDPROC));
    automapDraw->Remove();
    moduleManager->UnloadModules();
    CombatTelemetry::Shutdown();
    ObservationTelemetry::Invalidate();
    GameCallQueue::Shutdown();
    if (oogDraw) oogDraw->Remove();
    RoguelikeImbuePanel::Shutdown();
    if (imbuePanelDraw) imbuePanelDraw->Remove();
    if (normalTomeAffix) normalTomeAffix->Remove();
    if (runConsumableName) runConsumableName->Remove();
    if (gameLoop) gameLoop->Remove();
    startupApproved = false;
    initialized = false;
    return true;
}

namespace {
    // Live Experience.txt: one row for level caps, then one row per level;
    // seven class thresholds followed by the experience ratio.
    double LevelProgress(UnitAny* player, DWORD xp) {
        const auto* table = **Var_D2COMMON_sgptDataTable();
        const auto* levels = reinterpret_cast<const DWORD (*)[8]>(table->pExperience);
        const DWORD cls = player->dwTxtFileNo;
        const DWORD level = D2COMMON_GetUnitStat(player, STAT_LEVEL, 0);
        if (!levels || cls >= 7 || !level || level > 99) return 0;
        if (level >= levels[0][cls]) return double(level);
        const DWORD low = levels[level][cls], high = levels[level + 1][cls];
        return level - 1.0 + (high > low ? (double(xp) - low) / (high - low) : 0.0);
    }

    void DrawExperience(UnitAny* player) {
        const DWORD xp = D2COMMON_GetUnitStat(player, STAT_EXP, 0);
        const double progress = LevelProgress(player, xp);
        const DWORD elapsed = GetTickCount() - startTime;
        const double rate = elapsed ? (double(xp) - startXp) * 1000 / elapsed : 0;
        const double fraction = progress >= 99 ? 1.0 : progress - int(progress);
        wchar_t meter[96];
        swprintf_s(meter, L"%.2f%% (%+.2f%%) [%+.2f/s]", fraction * 100,
            (progress - startProgress) * 100, rate);
        DWORD width = 0, file = 0;
        const DWORD font = D2WIN_SetTextSize(6);
        D2WIN_GetTextWidthFileNo(meter, &width, &file);
        D2WIN_DrawText(meter, (**Var_D2CLIENT_ScreenSizeX() - width) / 2 - 100,
                       **Var_D2CLIENT_ScreenSizeY() - 60, White, 0);
        D2WIN_SetTextSize(font);
    }
}

void ClientDisplaySession(bool active) {
    if (!BH::initialized) return;
    inGame = active;
    if (!active) {
        __raise BH::moduleManager->OnGameExit();
        g_monstersRemaining = {};
        return;
    }
    // Install on the game thread once the client window exists, not in DllMain.
    if (!BH::OldWNDPROC)
        BH::OldWNDPROC = reinterpret_cast<WNDPROC>(SetWindowLongPtr(D2GFX_GetHwnd(),
            GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(GameWindowEvent)));
    UnitAny* player = D2CLIENT_GetPlayerUnit();
    startTime = GetTickCount();
    startXp = D2COMMON_GetUnitStat(player, STAT_EXP, 0);
    startProgress = LevelProgress(player, startXp);
    __raise BH::moduleManager->OnGameJoin();
    if (!BH::statsDisplay) BH::statsDisplay = new Drawing::StatsDisplay("Stats");
    else BH::statsDisplay->LoadConfig();
}

void DrawClientDisplay() {
    if (!inGame || !BH::initialized) return;
    UnitAny* player = D2CLIENT_GetPlayerUnit();
    if (!player || !player->pAct || !player->pPath || !player->pPath->pRoom1) return;
    if (App.game.experienceMeter.value && !D2CLIENT_GetUIState(UI_HELP_MENU))
        DrawExperience(player);
    if (refreshGround) {
        for (Room1* room = player->pAct->pRoom1; room; room = room->pRoomNext) {
            for (UnitAny* item = room->pUnitFirst; item; item = item->pRoomNext) {
                if (item->dwType != UNIT_ITEM || item->dwMode != ITEM_MODE_ON_GROUND) continue;
                item->dwFlags &= ~(UNITFLAG_NO_EXPERIENCE | UNITFLAG_REVEALED);
                item->dwFlags2 &= ~UNITFLAGEX_INVISIBLE;
                UnitItemInfo info{};
                if (!CreateUnitItemInfo(&info, item))
                    Item::ProcessItemPacketFilterRules(&info, nullptr);
            }
        }
        refreshGround = false;
    }
    __raise BH::moduleManager->OnDraw();
    Drawing::UI::Draw();
    Drawing::StatsDisplay::Draw();
    Drawing::Hook::Draw(Drawing::InGame);
}

bool BH::ReloadConfig() {
    if (!initialized) return false;
    App.config->LoadConfig();
    LoadLootFilter();
    moduleManager->ReloadConfig();
    if (statsDisplay) statsDisplay->LoadConfig();
    if (inGame) {
        refreshGround = true;
        PrintText(Gold, "Reloaded filter: %s", lootFilter->GetConfigName().c_str());
    }
    return true;
}

void BH::LoadLootFilter() {
    std::ifstream settings(path + "AppData\\launcherSettings.json");
    if (settings) {
        const auto launcher = json::parse(settings, nullptr, false);
        const json::json_pointer author("/SelectedAuthorAndFilter/selectedAuthor/author");
        const json::json_pointer name("/SelectedAuthorAndFilter/selectedFilter/name");
        if (launcher.contains(author) && launcher[author].is_string() &&
            launcher.contains(name) && launcher[name].is_string()) {
            const auto& file = launcher[name].get_ref<const std::string&>();
            if (!file.empty() && file != "." && file != ".." &&
                file.find_first_of("/\\:\0", 0, 4) == std::string::npos) {
                lootFilter->SetConfigName((launcher[author] == "Local Filter" ?
                    "filters\\local\\" : "filters\\online\\") + file);
                if (lootFilter->Parse()) return;
            }
        }
    }
    lootFilter->SetConfigName("loot.filter");
    if (lootFilter->Parse()) return;
    lootFilter->SetConfigName("default.filter");
    lootFilter->Parse();
}

void BH::CheckForD2GL()
{
	typedef int(__cdecl* d2glIsReady_t)();
	static d2glIsReady_t d2glIsReadyImpl = NULL;

	typedef BOOL(__stdcall* d2glConfigQueryImpl_t)(D2GLConfigId);
	static d2glConfigQueryImpl_t d2glConfigQueryImpl = NULL;

	HMODULE d2glHandle = GetModuleHandleA("glide3x.dll");
	d2glHandle = !d2glHandle ? GetModuleHandleA("ddraw.dll") : d2glHandle;

	if (d2glHandle)
	{
		FARPROC proc = GetProcAddress(d2glHandle, "d2glIsReady");
		d2glIsReadyImpl = proc ? (d2glIsReady_t)proc : NULL;

		proc = GetProcAddress(d2glHandle, "_d2glConfigQueryImpl@4");
		d2glConfigQueryImpl = proc ? (d2glConfigQueryImpl_t)proc : NULL;

	}

	if (d2glIsReadyImpl && d2glConfigQueryImpl)
	{
		App.d2gl.usingD2GL.value = true;
		App.d2gl.usingHDText.value = d2glConfigQueryImpl(D2GL_CONFIG_HD_TEXT);
	}
}

void BH::CheckForPD2()
{
	typedef BOOL(__stdcall* pd2PlaySoundImpl_t)(UnitAny*, int, int, int, BOOL);

	HMODULE pd2Handle = GetModuleHandleA("ProjectDiablo.dll");

	if (pd2Handle)
	{
		FARPROC proc = GetProcAddress(pd2Handle, "_D2Client_PlaySoundWithCustomVolumeOrPriority@20");
		App.pd2.pd2PlaySoundImpl = proc ? (pd2PlaySoundImpl_t)proc : NULL;

		proc = GetProcAddress(pd2Handle, "_D2Client_GetItemDiscoveryState@12");
		App.pd2.pd2GetItemDiscoveryStateImpl = proc ? (pd2GetItemDiscoveryStateImpl_t)proc : NULL;

		proc = GetProcAddress(pd2Handle, "_D2Client_GetItemStorageType@4");
		App.pd2.pd2GetItemStorageTypeImpl = proc ? (pd2GetItemStorageTypeImpl_t)proc : NULL;
	}
}

#ifdef __cplusplus
extern "C" {
#endif
	__declspec(dllexport) int __cdecl BHIsReady()
	{
		return BH::initialized;
	}

	__declspec(dllexport) int __stdcall BHGetConfig(BHConfigId configId)
	{
		if (!BH::initialized) return 0;
		switch (configId)
		{
		case BH_CONFIG_EXPERIENCEMETER:
			return App.game.experienceMeter.value;
		case BH_CONFIG_ADVANCEDSTATS:
			return App.general.statsOnRight.value;
		case BH_CONFIG_LOOTFILTER:
			return App.lootfilter.enableFilter.value;
		case BH_CONFIG_FILTERLEVEL:
			return App.lootfilter.filterLevel.value;
		case BH_CONFIG_NUMFILTERLEVELS:
			return itemObj->ItemFilterNames.size();
		case BH_CONFIG_LOOTNOTIFY:
			return App.lootfilter.detailedNotifications.value;
		case BH_CONFIG_SHOWITEMLEVEL:
			return App.lootfilter.showIlvl.value;
		case BH_CONFIG_ALWAYSSHOWSTATRANGE:
			return App.lootfilter.alwaysShowStatRanges.value;
		case BH_CONFIG_ALWAYSSHOWITEMS:
			return App.game.alwaysShowItems.value;
		case BH_CONFIG_DROPSOUNDS:
			return App.lootfilter.dropSounds.value;
		case BH_CONFIG_ADVANCEDSTATS_OPEN:
			return BH::statsDisplay && !BH::statsDisplay->IsMinimized();
		case BH_CONFIG_HIDE_GAME_PASSWORD:
			return App.screen.hideGamePassword.value;
		case BH_CONFIG_HEALINGPOTIONS:
			return App.lootfilter.hideHealingPotions.value;
		case BH_CONFIG_MANAPOTIONS:
			return App.lootfilter.hideManaPotions.value;
		case BH_CONFIG_ALWAYSSHOWUNDISCOVERED:
			return App.lootfilter.alwaysShowUndiscovered.value;
		case BH_CONFIG_ALWAYSSHOWUNOWNED:
			return App.lootfilter.alwaysShowUnowned.value;
		}

		return 0;
	}

	__declspec(dllexport) int __stdcall BHSetConfig(BHConfigId configId, int configVal)
	{
		BOOL bSave = FALSE;
		if (!BH::initialized) return 0;
		switch (configId)
		{
		case BH_CONFIG_EXPERIENCEMETER:
			App.game.experienceMeter.value = configVal;
			bSave = TRUE;
			break;
		case BH_CONFIG_ADVANCEDSTATS:
			App.general.statsOnRight.value = configVal;
			bSave = TRUE;
			break;

		case BH_CONFIG_LOOTFILTER:
			App.lootfilter.enableFilter.value = configVal;
			ResetCaches();
			refreshGround = true;
			bSave = TRUE;
			break;
		case BH_CONFIG_FILTERLEVEL:
			if (App.lootfilter.filterLevel.value != configVal)
			{
				if (configVal < 0 || static_cast<size_t>(configVal) >= itemObj->ItemFilterNames.size()) return 0;
				itemObj->ChangeFilterLevels(configVal);
				refreshGround = true;
			}
			return 1;
		case BH_CONFIG_LOOTNOTIFY:
			App.lootfilter.detailedNotifications.value = configVal;
			bSave = TRUE;
			break;
		case BH_CONFIG_SHOWITEMLEVEL:
			App.lootfilter.showIlvl.value = configVal;
			bSave = TRUE;
			break;
		case BH_CONFIG_ALWAYSSHOWSTATRANGE:
			App.lootfilter.alwaysShowStatRanges.value = configVal;
			bSave = TRUE;
			break;
		case BH_CONFIG_ALWAYSSHOWITEMS:
			App.game.alwaysShowItems.value = configVal;
			bSave = TRUE;
			break;
		case BH_CONFIG_SHOWSTATRANGEPRIMARY:
			App.lootfilter.showStatRangesPrimary.value = configVal;
			bSave = TRUE;
			break;
		case BH_CONFIG_SHOWSTATRANGESECONDARY:
			App.lootfilter.showStatRangesSecondary.value = configVal;
			bSave = TRUE;
			break;
		case BH_CONFIG_USINGHDTEXT:
			App.d2gl.usingHDText.value = configVal;
			return 1;
		case BH_CONFIG_DROPSOUNDS:
			App.lootfilter.dropSounds.value = configVal;
			bSave = TRUE;
			break;
		case BH_CONFIG_HIDE_GAME_PASSWORD:
			App.screen.hideGamePassword.value = configVal;
			bSave = TRUE;
			break;
		case BH_CONFIG_HEALINGPOTIONS:
			App.lootfilter.hideHealingPotions.value = configVal;
			refreshGround = true;
			bSave = TRUE;
			break;
		case BH_CONFIG_MANAPOTIONS:
			App.lootfilter.hideManaPotions.value = configVal;
			refreshGround = true;
			bSave = TRUE;
			break;
		case BH_CONFIG_ALWAYSSHOWUNDISCOVERED:
			App.lootfilter.alwaysShowUndiscovered.value = configVal;
			refreshGround = true;
			bSave = TRUE;
			break;
		case BH_CONFIG_ALWAYSSHOWUNOWNED:
			App.lootfilter.alwaysShowUnowned.value = configVal;
			refreshGround = true;
			bSave = TRUE;
			break;
		}

		if (bSave)
		{
			App.config->SaveConfig();
			return 1;
		}
		return 0;
	}

	__declspec(dllexport) int __stdcall BHInteract(BHConfigId configId)
	{
		if (!BH::initialized) return 0;
		switch (configId)
		{
		case BH_CONFIG_EXPERIENCEMETER:
			return BHSetConfig(configId, !App.game.experienceMeter.value);
		case BH_CONFIG_ADVANCEDSTATS:
			if (!BH::statsDisplay) return 0;
			if (BH::statsDisplay->IsMinimized()) BH::statsDisplay->LoadConfig();
			BH::statsDisplay->SetMinimized(!BH::statsDisplay->IsMinimized());
			return 1;
		case BH_CONFIG_RELOAD:
			return BH::ReloadConfig();
		case BH_CONFIG_INCREASEFILTER:
			return BHSetConfig(BH_CONFIG_FILTERLEVEL, App.lootfilter.filterLevel.value + 1);
		case BH_CONFIG_DECREASEFILTER:
			return BHSetConfig(BH_CONFIG_FILTERLEVEL, App.lootfilter.filterLevel.value - 1);
		case BH_CONFIG_RESTOREFILTER:
			return BHSetConfig(BH_CONFIG_FILTERLEVEL, App.lootfilter.lastFilterLevel.value);
		default:
			return 0;
		}
	}
	__declspec(dllexport) UnitAny* __cdecl BHShowPlayersGear()
	{
		if (!BH::initialized || !inGame) return nullptr;
		UnitAny* selectedUnit = D2CLIENT_GetSelectedUnit();
		if (!selectedUnit || selectedUnit == D2CLIENT_GetPlayerUnit() ||
			(selectedUnit->dwType != UNIT_PLAYER && selectedUnit->dwType != UNIT_MONSTER) ||
			!selectedUnit->pInventory) return nullptr;
		if (selectedUnit->dwType == UNIT_PLAYER ?
			(selectedUnit->dwMode != PLAYER_MODE_DEATH && selectedUnit->dwMode != PLAYER_MODE_DEAD) :
			(selectedUnit->dwTxtFileNo == 291 || selectedUnit->dwTxtFileNo == 357 ||
			 selectedUnit->dwTxtFileNo == 417 || selectedUnit->dwTxtFileNo == 418))
		{
			Item::Inspect(selectedUnit);
			if (!D2CLIENT_GetUIState(0x01))
			{
				D2CLIENT_SetUIVar(0x01, 0, 0);
			}
			return selectedUnit;
		}
		return NULL;
	}

	__declspec(dllexport) void __stdcall BHSetMonstersRemaining(int nActive, int nCount)
	{
		g_monstersRemaining.active = nActive;
		g_monstersRemaining.count = nCount;
	}

#ifdef __cplusplus
}
#endif
