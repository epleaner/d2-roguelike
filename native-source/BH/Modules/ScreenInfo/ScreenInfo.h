#pragma once
#include "../../D2Structs.h"
#include "../Module.h"
#include "../../Config.h"
#include "../../Drawing.h"

struct AutomapReplace {
    std::string key;
    std::string value;
};

class ScreenInfo : public Module {
    DWORD gameTimer = 0;
    void PasteFromClipboard();
public:
    ScreenInfo() : Module("Screen Info") {}
    void OnGameJoin() override { gameTimer = GetTickCount(); }
    void OnKey(bool up, BYTE key, LPARAM lParam, bool* block) override;
    void OnRightClick(bool up, int x, int y, bool* block) override;
    void OnAutomapDraw() override;
};
