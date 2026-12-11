#include "GameState.h"
#include "GameCallQueue.h"
#include "GameplayActions.h"
#include "D2Ptrs.h"
#include "ServerSpawns.h"
namespace RoguelikeImbuePanel { void Tick(); void OutOfGame(); }
#include <cstdint>
#include <cstring>
#include <cwchar>

namespace {
void HideMainMenuButton(Button& button) {
    button.dwState = 0;
    button.dwHotKey = 0;
    button.OnPress = nullptr;
}

void SetMainMenuPatchLabel(Control* control) {
    if (!control) return;
    auto* line = static_cast<TextBox*>(control)->pFirstText;
    auto* label = line ? line->wText[0] : nullptr;
    constexpr wchar_t version[] = L"PD2 14.2";
    // The stock caption is an owned textbox string. Keep its allocation
    // and length intact rather than replacing a pointer the game frees.
    if (!label || std::wcscmp(label, L"PD2 LIVE") != 0) return;
    MEMORY_BASIC_INFORMATION region{};
    if (!VirtualQuery(label, &region, sizeof(region)) ||
        (region.Protect != PAGE_READWRITE && region.Protect != PAGE_WRITECOPY) ||
        reinterpret_cast<uintptr_t>(label) + sizeof(version) >
            reinterpret_cast<uintptr_t>(region.BaseAddress) + region.RegionSize)
        return;
    std::memcpy(label, version, sizeof(version));
}

void SimplifyMainMenu() {
    // The pinned S14 main menu uses virtual 800x600 coordinates.
    // Match the complete cluster regardless of the player's UI language.
    constexpr DWORD bottoms[] = {324, 366, 391, 433, 568};
    Button* buttons[5]{};
    Control* patchLabel = nullptr;
    unsigned visited = 0;
    for (auto* control = *p_D2WIN_FirstControl; control && visited++ < 32;
         control = control->pNext) {
        if (control->dwType == 4 && control->dwPosX == 0 && control->dwPosY == 599 &&
            control->dwSizeX == 200 && control->dwSizeY == 40)
            patchLabel = control;
        if (control->dwType != 6 || control->dwPosX != 264 ||
            control->dwSizeX != 272 || control->dwState != 5 || !control->OnPress)
            continue;
        for (unsigned i = 0; i < 5; ++i) {
            if (control->dwPosY != bottoms[i] || control->dwSizeY != (i == 2 ? 25 : 35))
                continue;
            if (buttons[i]) return;
            buttons[i] = static_cast<Button*>(control);
        }
    }
    for (auto* button : buttons)
        if (!button) return;
    HideMainMenuButton(*buttons[1]);
    HideMainMenuButton(*buttons[2]);
    SetMainMenuPatchLabel(patchLabel);
    // Credits/Cinematics begin at 503; leave the stock seven-pixel row spacing.
    buttons[0]->dwPosY = 454;
    buttons[3]->dwPosY = 496;
}
}

void OOGDraw() {
    SimplifyMainMenu();
	GameState::Update();
    if (!GameState::IsGameReady()) GameplayActions::ResetNpc();
    if (!GameState::IsGameReady()) RoguelikeImbuePanel::OutOfGame();
	GameCallQueue::ProcessPending();
}

void GameLoop() {
	GameState::Update();
	GameCallQueue::ProcessPending();
    GameplayActions::TickNpc();
    ServerSpawns::SettleRunFrame();
    RoguelikeImbuePanel::Tick();
}

