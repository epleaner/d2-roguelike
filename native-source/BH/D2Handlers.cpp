#include "GameState.h"
#include "GameCallQueue.h"
#include "GameplayActions.h"
#include "D2Ptrs.h"
#include "ServerSpawns.h"

namespace {
void HideMainMenuButton(Button& button) {
    button.dwState = 0;
    button.dwHotKey = 0;
    button.OnPress = nullptr;
}

void SimplifyMainMenu() {
    // The pinned S14 main menu uses virtual 800x600 coordinates.
    // Match the complete cluster regardless of the player's UI language.
    constexpr DWORD bottoms[] = {324, 366, 391, 433, 568};
    Button* buttons[5]{};
    unsigned visited = 0;
    for (auto* control = *p_D2WIN_FirstControl; control && visited++ < 32;
         control = control->pNext) {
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
    buttons[3]->dwPosY = bottoms[1];
}
}

void OOGDraw() {
    SimplifyMainMenu();
	GameState::Update();
    if (!GameState::IsGameReady()) GameplayActions::ResetNpc();
	GameCallQueue::ProcessPending();
}

void GameLoop() {
	GameState::Update();
	GameCallQueue::ProcessPending();
    GameplayActions::TickNpc();
    ServerSpawns::SettleRunFrame();
}

