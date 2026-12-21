#include "../../D2Ptrs.h"
#include "../../D2Helpers.h"
#include "../../D2Stubs.h"
#include "../../D2Intercepts.h"
#include "MapNotify.h"
#include "../../BH.h"
#include "../../Drawing.h"
#include "../Item/ItemDisplay.h"
#include "../Item/Item.h"
#include "../../Modules/GameSettings/GameSettings.h"

#pragma optimize( "", off)

using namespace Drawing;


MapNotify::MapNotify() : Module("MapNotify") {
	ReadConfig();
}

void MapNotify::LoadConfig() {
	ReadConfig();
}

void MapNotify::ReadConfig() {
}

void MapNotify::OnLoad() {
	ReadConfig();
}

void MapNotify::OnKey(bool up, BYTE key, LPARAM lParam, bool* block) {
	//bool ctrlState = ((GetKeyState(VK_LCONTROL) & 0x80) || (GetKeyState(VK_RCONTROL) & 0x80));
	//if (key == App.general.reloadConfigCtrl.hotkey && ctrlState || key == App.general.reloadConfig.hotkey && !ctrlState) {
	//	*block = true;
	//	if (up)
	//		BH::ReloadConfig();
	//	return;
	//}
	return;
}

void MapNotify::OnUnload() {
}

void MapNotify::OnLoop() {
}


void MapNotify::OnDraw() {
	if (!App.lootfilter.enableFilter.value || MapRuleList.empty()) return;
	UnitAny* player = D2CLIENT_GetPlayerUnit();

	if (!player || !player->pAct)
		return;
	// We're looping over all items and setting 2 flags:
	// UNITFLAG_NO_EXPERIENCE - Whether the item has been checked for a drop notification (to prevent checking it again)
	// UNITFLAG_REVEALED      - Whether the item should be notified and drawn on the automap
	// To my knowledge these flags arent typically used on items. So we can abuse them for our own use.
	for (Room1* room1 = player->pAct->pRoom1; room1; room1 = room1->pRoomNext) {
		for (UnitAny* unit = room1->pUnitFirst; unit; unit = unit->pRoomNext) {
			if (unit->dwType == UNIT_ITEM && unit->dwMode == ITEM_MODE_ON_GROUND &&
				unit->pItemData && !(unit->dwFlags & UNITFLAG_NO_EXPERIENCE)) {
				// S14 filters at packet time, before the drop sound and notifications.
				unit->dwFlags |= UNITFLAG_NO_EXPERIENCE;
				if (unit->dwFlags2 & UNITFLAGEX_INVISIBLE) continue;
				DWORD dwFlags = unit->pItemData->dwFlags;
				UnitItemInfo uInfo;
				if (!CreateUnitItemInfo(&uInfo, unit)) {
					for (vector<Rule*>::iterator it = MapRuleList.begin(); it != MapRuleList.end(); it++) {
						int filterLevel = Item::GetFilterLevel();
						if (filterLevel != 0 && (*it)->action.pingLevel < filterLevel && (*it)->action.pingLevel != -1) continue;

						if ((*it)->Evaluate(&uInfo))
						{
							if ((unit->dwFlags & UNITFLAG_REVEALED) == 0x0 &&
								App.lootfilter.enableFilter.value && App.lootfilter.detailedNotifications.value != 0 &&
								(App.lootfilter.detailedNotifications.value == 1 || (dwFlags & ITEM_NEW)))
							{
								SoundsTxt* pSoundsTxt = *p_D2CLIENT_SoundsTxt;
								int soundID = (*it)->action.soundID;
								if (App.pd2.pd2PlaySoundImpl && App.lootfilter.dropSounds.value && pSoundsTxt && soundID > 0 && soundID < *p_D2CLIENT_SoundRecords)
								{
									pSoundsTxt = pSoundsTxt + soundID;
									if (pSoundsTxt && pSoundsTxt->loop == 0 && pSoundsTxt->nSoundGroup != 2)
									{
										App.pd2.pd2PlaySoundImpl(NULL, soundID, pSoundsTxt->volume, 255, TRUE);
									}
								}

								std::string itemName = GetItemName(unit);
								regex trimName("^\\s*(?:(?:\\s*?)(ÿc[0123456789;:]))*\\s*(.*?\\S)\\s*(?:ÿc[0123456789;:])*\\s*$");	// Matches on leading/trailing spaces (skips most color codes)
								itemName = regex_replace(itemName, trimName, "$1$2");												// Trims the matched spaces from notifications
								size_t start_pos = 0;
								while ((start_pos = itemName.find('\n', start_pos)) != std::string::npos) {
									itemName.replace(start_pos, 1, " - ");
									start_pos += 3;
								}
								PrintText(ItemColorFromQuality(unit->pItemData->dwQuality), "%s", itemName.c_str());
							}
							unit->dwFlags |= UNITFLAG_REVEALED;
							break;
						}
					}
				}
			}
		}
	}
}

void MapNotify::OnAutomapDraw() {
	UnitAny* player = D2CLIENT_GetPlayerUnit();

	if (!player || !player->pAct)
		return;

    for (Room1* room = player->pAct->pRoom1; room; room = room->pRoomNext) {
        for (UnitAny* unit = room->pUnitFirst; unit; unit = unit->pRoomNext) {
            if (unit->dwType != UNIT_ITEM || unit->dwMode != ITEM_MODE_ON_GROUND ||
                !(unit->dwFlags & UNITFLAG_REVEALED) || (unit->dwFlags2 & UNITFLAGEX_INVISIBLE) ||
                !unit->pItemPath) continue;
            UnitItemInfo info;
            if (CreateUnitItemInfo(&info, unit)) continue;
            POINT point;
            Drawing::Hook::ScreenToAutomap(&point, unit->pItemPath->dwPosX, unit->pItemPath->dwPosY);
            for (const auto& action : map_action_cache.Get(&info)) {
                if (Item::GetFilterLevel() && action.pingLevel != -1 &&
                    action.pingLevel < static_cast<int>(Item::GetFilterLevel())) continue;
                auto box = [&](int radius, int color) {
                    if (color != UNDEFINED_COLOR)
                        Drawing::Boxhook::Draw(point.x - radius, point.y - radius,
                            radius * 2, radius * 2, color, Drawing::BTHighlight);
                };
                box(4, action.borderColor);
                box(3, action.colorOnMap);
                box(2, action.dotColor);
                box(1, action.pxColor);
                if (action.stopProcessing) break;
            }
        }
    }
}

void MapNotify::OnGameJoin() {
}

void MapNotify::OnGamePacketRecv(BYTE* packet, bool* block) {
}

#pragma optimize( "", on)
