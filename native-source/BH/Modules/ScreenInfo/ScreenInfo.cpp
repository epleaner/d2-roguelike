#include "Screeninfo.h"
#include "../../BH.h"
#include "../../D2Ptrs.h"
#include "../../D2Stubs.h"
#include "../Item/ItemDisplay.h"
#include "../../D2Version.h"
#include <time.h>
#include <set>
#include <vector>

using namespace Drawing;

void ScreenInfo::PasteFromClipboard()
{
	if (!IsClipboardFormatAvailable(CF_UNICODETEXT))
		return;

	OpenClipboard(NULL);
	HGLOBAL glob = GetClipboardData(CF_UNICODETEXT);
	wchar_t* cbtext = (wchar_t*)GlobalLock(glob);
	if (!cbtext)
	{
		GlobalUnlock(glob);
		CloseClipboard();
		return;
	}
	size_t len = wcslen(cbtext);
	std::wstring text(cbtext, len);
	GlobalUnlock(glob);
	CloseClipboard();

	HWND hWnd = D2GFX_GetHwnd();
	for (unsigned int i = 0; i < len; i++)
	{
		PostMessageW(hWnd, WM_CHAR, (WPARAM)text[i], 0);
	}
}

void ScreenInfo::OnKey(bool up, BYTE key, LPARAM lParam, bool* block)
{
	if (up)
		return;

	bool ctrlState = ((GetKeyState(VK_LCONTROL) & 0x80) || (GetKeyState(VK_RCONTROL) & 0x80));
	// Ctrl+V paste in chat console
	if (key == 0x56 && ctrlState && D2CLIENT_GetUIState(UI_CHAT_CONSOLE))
	{
		*block = true;
		PasteFromClipboard();
	}
}


// Right-clicking in the chat console pastes from the clipboard
void ScreenInfo::OnRightClick(bool up, int x, int y, bool* block)
{
	if (up)
		return;

	int left = 130, top = 500, width = 540, height = 42;
	if (D2CLIENT_GetUIState(UI_CHAT_CONSOLE) && x >= left && x <= (left + width) && y >= top && y <= (top + height))
	{
		*block = true;
		PasteFromClipboard();
	}
}

void ScreenInfo::OnAutomapDraw()
{
	GameStructInfo* pInfo = (*p_D2CLIENT_GameInfo);
	BnetData* pData = (*p_D2LAUNCH_BnData);
	UnitAny* pUnit = D2CLIENT_GetPlayerUnit();
	char* szDiff[3] = { "Normal", "Nightmare", "Hell" };
	if (!pInfo || !pData || !pUnit || !pUnit->pPlayerData || !pUnit->pPath ||
		!pUnit->pPath->pRoom1 || !pUnit->pPath->pRoom1->pRoom2 || !pUnit->pPath->pRoom1->pRoom2->pLevel)
		return;
	int y = 6 + (BH::cGuardLoaded ? 16 : 0);

	char gameTime[20];
	int nTime = ((GetTickCount() - gameTimer) / 1000);
	sprintf_s(gameTime, 20, "%.2d:%.2d:%.2d", nTime / 3600, (nTime / 60) % 60, nTime % 60);

	time_t tTime;
	time(&tTime);
	CHAR szTime[128] = "";
	struct tm time;
	localtime_s(&time, &tTime);
	strftime(szTime, sizeof(szTime), "%I:%M:%S %p", &time);

	// The call to GetLevelName somehow invalidates pUnit. This is only observable in O2 builds. The game
	// will crash when you attempt to open the map (which calls OnAutomapDraw function). We need to get the player unit
	// again after calling this function. It may be a good idea in general not to store the return value of
	// GetPlayerUnit.
	char* level = UnicodeToAnsi(D2CLIENT_GetLevelName(pUnit->pPath->pRoom1->pRoom2->pLevel->dwLevelNo));
	std::string szLevel = std::string(level);

	pUnit = D2CLIENT_GetPlayerUnit();
	if (!pUnit) return;

	CHAR szPing[10] = "";
	sprintf_s(szPing, sizeof(szPing), "%d", *p_D2CLIENT_Ping);

	DWORD levelId = pUnit->pPath->pRoom1->pRoom2->pLevel->dwLevelNo;
	LevelsTxt* levelTxt = &(*p_D2COMMON_sgptDataTable)->pLevelsTxt[levelId];
	WORD areaLevel = 0;

	std::string szAreaLevel = "";

	if (pData->nCharFlags & PLAYER_TYPE_EXPANSION)
	{
		areaLevel = levelTxt->wMonLvlEx[D2CLIENT_GetDifficulty()];
	}
	else
	{
		areaLevel = levelTxt->wMonLvl[D2CLIENT_GetDifficulty()];
	}

	const auto zone = pUnit->pPlayerData->nCorruptZone;
	if (zone > 0 && zone < ValidCorruptZones.size())
	{
		const auto& sCorruptZoneIds = ValidCorruptZones[zone];
		if (sCorruptZoneIds.find(levelId) != sCorruptZoneIds.end())
		{
			areaLevel = 85;
			szAreaLevel = to_string(areaLevel);
			szLevel = "ÿc;" + szLevel + " (" + to_string(szAreaLevel) + ")";
		}
		else
		{
			if (areaLevel > 0)
			{
				szAreaLevel = to_string(areaLevel);
				szLevel = szLevel + " (" + to_string(szAreaLevel) + ")";
			}
		}
	}
	else if (areaLevel > 0)
	{
		szAreaLevel = to_string(areaLevel);
		szLevel = szLevel + " (" + to_string(szAreaLevel) + ")";
	}

	AutomapReplace automap[] = {
		{"GAMENAME", pData->szGameName},
		{"GAMEPASS", App.screen.hideGamePassword.value && pData->szGamePass[0] != 0 ? "**" : pData->szGamePass},
		{"GAMEIP", pData->szGameIP},
		{"GAMEDIFF", szDiff[D2CLIENT_GetDifficulty()]},
		{"ACCOUNTNAME", pData->szAccountName},
		{"CHARNAME", pUnit->pPlayerData->szName},
		{"LEVEL", szLevel},
		{"PING", szPing},
		{"GAMETIME", gameTime},
		{"REALTIME", szTime},
		{"AREALEVEL", szAreaLevel}
	};

	for (vector<string>::iterator it = App.screen.automapInfo.values.begin(); it < App.screen.automapInfo.values.end(); it++)
	{
		string key;
		key.assign(*it);
		for (int n = 0; n < sizeof(automap) / sizeof(automap[0]); n++)
		{
			if (key.find("%" + automap[n].key + "%") == string::npos)
				continue;
			if (automap[n].value.length() == 0)
				key = "";
			else
				key.replace(key.find("%" + automap[n].key + "%"), automap[n].key.length() + 2, automap[n].value);
		}
		if (key.length() > 0)
		{
			Texthook::Draw(*p_D2CLIENT_ScreenSizeX - 10, y, Right, 0, Gold, "%s", key.c_str());
			y += 16;
		}
	}

	if (g_monstersRemaining.active)
	{
		char szMonsters[32];
		int nCount = g_monstersRemaining.count;
		if (nCount <= 0)
		{
			sprintf_s(szMonsters, sizeof(szMonsters), "0 Monsters Remaining");
		}
		else if (nCount > 100)
		{
			sprintf_s(szMonsters, sizeof(szMonsters), "100+ Monsters Remaining");
		}
		else
		{
			sprintf_s(szMonsters, sizeof(szMonsters), "%d Monsters Remaining", nCount);
		}
		Texthook::Draw(*p_D2CLIENT_ScreenSizeX - 10, y, Right, 0, Gold, "%s", szMonsters);
		y += 16;
	}

	if (pUnit->pPlayerData && pUnit->pPlayerData->nItemAllocation != 0)
	{
		Texthook::Draw(*p_D2CLIENT_ScreenSizeX - 10, y, Right, 0, Gold, "%s", "Allocated Loot");
	}

	delete[] level;
}
