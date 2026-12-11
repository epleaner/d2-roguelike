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

namespace ServerSpawns { void ShutdownMarketPriceHook(); unsigned TooltipRunDepth(); }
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
    // Client inventory-name callsite: mov al,[ebp+12a], after stock name
    // construction. BH's full Item module is intentionally not initialized.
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

    bool IsBankedTomeTooltipItem(const ItemData* item, const ItemsTxt* base) {
        return item && base &&
            RoguelikeDepthMagic::TomeIdentity(item->dwQuality, base->szCode);
    }
    const wchar_t* TomeDepthLabel(unsigned stat) {
        switch (stat) {
        case 80: return L"%u%% Better Chance of Getting Magic Items";
        case 85: return L"+%u%% to Experience Gained";
        case 39: return L"All Resistances +%u";
        case 0: return L"+%u to All Attributes";
        case 76: return L"Increase Maximum Life %u%%";
        case 77: return L"Increase Maximum Mana %u%%";
        case 105: return L"%u%% Faster Cast Rate";
        case 93: return L"%u%% Increased Attack Speed";
        case 96: return L"%u%% Faster Run/Walk";
        case 99: return L"%u%% Faster Hit Recovery";
        case 36: return L"Physical Damage Reduced by %u%%";
        case 119: return L"%u%% Bonus to Attack Rating";
        case 60: return L"%u%% Life Stolen per Hit";
        case 62: return L"%u%% Mana Stolen per Hit";
        default: return nullptr;
        }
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
        const bool charm = text && RoguelikeDepthMagic::CharmCode(text->szCode);
        const unsigned legacyMask = charm && !bankedTome ?
            RoguelikeDepthMagic::LegacyCharmMask(D2COMMON_GetUnitStat(
                item, RoguelikeDepthMagic::kLegacyCharmStatId, 0)) : 0;
        if (bankedTome) {
            constexpr wchar_t heading[] = L"\u00ffc8Based on run depth\u00ffc0\n";
            constexpr size_t headingLength = _countof(heading) - 1;
            if (headingLength + 1 > capacity - length) return;
            wmemcpy(out + length, heading, headingLength + 1);
            length += headingLength;
        }
        unsigned depth = 0;
        bool depthLoaded = false;
        for (const auto& effect : RoguelikeDepthMagic::kEffects) {
            const bool legacyMagicFind = effect.statId == 80 && effect.charmBit == 1u;
            const bool legacyExperience = effect.statId == 85 && effect.charmBit == 2u;
            const unsigned charmMask = !effect.tomeIntrinsic && bankedTome ?
                RoguelikeDepthMagic::BankMask(effect.charmStatId,
                    D2COMMON_GetUnitStat(item, effect.charmStatId, 0)) :
                (!effect.tomeIntrinsic && (legacyMagicFind || legacyExperience) ?
                    legacyMask : 0u);
            if (!(effect.tomeIntrinsic ? bankedTome :
                RoguelikeDepthMagic::Matches(effect, data->wPrefix, data->wSuffix) ||
                (charmMask & effect.charmBit))) continue;
            if (!depthLoaded) {
                depth = ServerSpawns::TooltipRunDepth();
                depthLoaded = true;
            }
            wchar_t line[128];
            const wchar_t* label = bankedTome ? TomeDepthLabel(effect.statId) : nullptr;
            if (!label) label = effect.tooltip;
            const wchar_t* format = bankedTome ?
                label :
                L"+%u%% to %ls (based on run depth)";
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

    // Hashes and both executable sites have passed. Pin this DLL for the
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
    initialized = true;
}

bool BH::Shutdown() {
    if (!initialized) return true;
    // Only an explicit call outside loader lock may perform this shutdown.
    CombatTelemetry::Shutdown();
    ObservationTelemetry::Invalidate();
    ServerSpawns::ShutdownMarketPriceHook();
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

extern "C" __declspec(dllexport) int __cdecl BHIsReady() {
    return BH::initialized;
}
