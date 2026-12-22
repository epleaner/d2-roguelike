#include "GameState.h"
#include "GameCallQueue.h"
#include "GameplayActions.h"
#include "D2Ptrs.h"
#include "ServerSpawns.h"
#include "BH.h"
#include "Drawing.h"
namespace RoguelikeImbuePanel { void Tick(); void OutOfGame(); }
namespace ServerSpawns {
void DrawMonsterDot(int x, int y) {
    POINT p;
    Drawing::Hook::ScreenToAutomap(&p, x, y);
    constexpr int radius = 1;
    if (p.x < radius || p.y < radius || p.x + radius > int(*p_D2CLIENT_ScreenSizeX) ||
        p.y + radius > int(*p_D2CLIENT_ScreenSizeY)) return;
    Drawing::Boxhook::Draw(p.x - radius, p.y - radius, 2 * radius, 2 * radius,
        0x62, Drawing::BTHighlight); // Bright red in the act palettes.
}
}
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
    if (BH::initialized && GameState::IsGameReady()) __raise BH::moduleManager->OnLoop();
    ServerSpawns::SettleRunFrame();
    RoguelikeImbuePanel::Tick();
}


#include "D2Handlers.h"

void GameAutomapDraw() {
	if (BH::initialized && GameState::IsGameReady()) {
		__raise BH::moduleManager->OnAutomapDraw();
		ServerSpawns::DrawMonsterDots();
	}
}

// ProjectDiablo already owns the command-input callsite on S14.
LONG WINAPI GameWindowEvent(HWND hWnd, UINT uMsg, WPARAM wParam, LPARAM lParam) {

	if (!BH::initialized || !GameState::IsGameReady() ||
		(uMsg != WM_LBUTTONDOWN && uMsg != WM_LBUTTONUP && uMsg != WM_RBUTTONDOWN &&
		 uMsg != WM_RBUTTONUP && uMsg != WM_KEYDOWN && uMsg != WM_KEYUP))
		return CallWindowProcA(BH::OldWNDPROC, hWnd, uMsg, wParam, lParam);
	bool blockEvent = false;
	int mouseX = (*p_D2CLIENT_MouseX);
	int mouseY = (*p_D2CLIENT_MouseY);
	bool ctrlState = GetAsyncKeyState(VK_CONTROL) & 0x8000;

	if (uMsg == WM_LBUTTONDOWN) {
		if (Drawing::Hook::LeftClick(false, mouseX, mouseY))
			blockEvent = true;
		if (Drawing::UI::LeftClick(false, mouseX, mouseY))
			blockEvent = true;
		if (Drawing::StatsDisplay::Click(false, mouseX, mouseY))
			blockEvent = true;
		__raise BH::moduleManager->OnLeftClick(false, mouseX, mouseY, &blockEvent);
	}

	if (uMsg == WM_LBUTTONUP) {
		if (Drawing::Hook::LeftClick(true, mouseX, mouseY))
			blockEvent = true;
		if (Drawing::UI::LeftClick(true, mouseX, mouseY))
			blockEvent = true;
		if (Drawing::StatsDisplay::Click(true, mouseX, mouseY))
			blockEvent = true;
		__raise BH::moduleManager->OnLeftClick(true, mouseX, mouseY, &blockEvent);
	}

	if (uMsg == WM_RBUTTONDOWN) {
		if (Drawing::Hook::RightClick(false, mouseX, mouseY))
			blockEvent = true;
		if (Drawing::UI::RightClick(false, mouseX, mouseY))
			blockEvent = true;
		if (Drawing::StatsDisplay::Click(false, mouseX, mouseY))
			blockEvent = true;
		__raise BH::moduleManager->OnRightClick(false, mouseX, mouseY, &blockEvent);
	}

	if (uMsg == WM_RBUTTONUP) {
		if (Drawing::Hook::RightClick(true, mouseX, mouseY))
			blockEvent = true;
		if (Drawing::UI::RightClick(true, mouseX, mouseY))
			blockEvent = true;
		if (Drawing::StatsDisplay::Click(true, mouseX, mouseY))
			blockEvent = true;
		__raise BH::moduleManager->OnRightClick(true, mouseX, mouseY, &blockEvent);
	}

	if ((ctrlState && wParam == 0x56) || !D2CLIENT_GetUIState(UI_CHAT_CONSOLE)) {
		if (uMsg == WM_KEYDOWN) {
			if (Drawing::Hook::KeyClick(false, wParam, lParam))
				return NULL;
			if (Drawing::StatsDisplay::KeyClick(false, wParam, lParam))
				return NULL;
			__raise BH::moduleManager->OnKey(false, wParam, lParam, &blockEvent);
		}

		if (uMsg == WM_KEYUP) {
			if (Drawing::Hook::KeyClick(true, wParam, lParam))
				return NULL;
			if (Drawing::StatsDisplay::KeyClick(true, wParam, lParam))
				return NULL;
			__raise BH::moduleManager->OnKey(true, wParam, lParam, &blockEvent);
		}
	}

	return blockEvent ? NULL : (LONG)CallWindowProcA(BH::OldWNDPROC, hWnd, uMsg, wParam, lParam);
}

