#include "D2Helpers.h"
#include "D2Ptrs.h"
#include "D2Stubs.h"
#include "Common.h"
#include "Constants.h"
#include <cstring>

int quality_to_color[] = {
	White, // none
	White, // inferior
	White, // normal
	White, // superior
	Blue, // magic
	Green, // set
	Yellow, // rare
	Gold, // unique
	Orange // craft
};

int ItemColorFromQuality(unsigned int quality) {
	return quality_to_color[quality];
}
UnitAny* D2CLIENT_GetCurrentInteractingNPC() {
	const BYTE* client = reinterpret_cast<const BYTE*>(GetModuleHandleA("D2Client.dll"));
	if (!client) return nullptr;
	const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(client);
	if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew < sizeof(IMAGE_DOS_HEADER) ||
		static_cast<DWORD>(dos->e_lfanew) > 0x135000 - sizeof(IMAGE_NT_HEADERS32)) return nullptr;
	const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS32*>(client + dos->e_lfanew);
	if (nt->Signature != IMAGE_NT_SIGNATURE || nt->FileHeader.Machine != IMAGE_FILE_MACHINE_I386 ||
		nt->FileHeader.TimeDateStamp != 0x4B95CA3E || nt->OptionalHeader.SizeOfImage != 0x135000 ||
		nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR32_MAGIC) return nullptr;
	// S13 RVA 45A90: mov eax,[interactionGUID]; mov [ecx],eax;
	// mov eax,[interactionType]; ret. Trade callback 4AEE0 uses this same GUID.
	const BYTE* getter = client + 0x45A90;
	DWORD idAddress = 0, typeAddress = 0;
	std::memcpy(&idAddress, getter + 1, sizeof(DWORD));
	std::memcpy(&typeAddress, getter + 8, sizeof(DWORD));
	if (getter[0] != 0xA1 || getter[5] != 0x89 || getter[6] != 0x01 ||
		getter[7] != 0xA1 || getter[12] != 0xC3 ||
		idAddress != reinterpret_cast<uintptr_t>(client + 0x11971D) ||
		typeAddress != reinterpret_cast<uintptr_t>(client + 0x119721) ||
		*reinterpret_cast<const DWORD*>(typeAddress) != UNIT_MONSTER) return nullptr;
	const DWORD id = *reinterpret_cast<const DWORD*>(idAddress);
	UnitAny* npc = D2CLIENT_FindServerSideUnit(id, UNIT_MONSTER);
	return npc && npc->dwType == UNIT_MONSTER && npc->dwUnitId == id ? npc : nullptr;
}



RosterUnit* FindPlayerRoster(DWORD unitId) {
	for (RosterUnit* roster = (*p_D2CLIENT_PlayerUnitList); roster; roster = roster->pNext) {
		if (roster->dwUnitId == unitId)
			return roster;
	}
	return NULL;
}

int GetRelation(UnitAny* unit) {
	UnitAny* player = D2CLIENT_GetPlayerUnit();
	RosterUnit* roster;
	RosterUnit* playerRoster = FindPlayerRoster(player->dwUnitId);

	//Neutral = 2, Partied = 3, You = 1, Hostile = 4
	if (!unit || !player)
		return 2;

	switch (unit->dwType) {
	case UNIT_PLAYER://Player

		// Check if we are the unit.
		if (unit->dwUnitId == player->dwUnitId)
			return 1;//You

		// Check if we are in a party with unit.
		roster = FindPlayerRoster(unit->dwUnitId);
		if (playerRoster && roster && playerRoster->wPartyId == roster->wPartyId && roster->wPartyId != INVALID_PARTY_ID)
			return 3;//Partied

		// Check if unit is hostile towards us
		if (TestPvpFlag_STUB(unit->dwUnitId, player->dwUnitId, 8))
			return 4;

		return 2;
		break;
	case UNIT_MONSTER://Monster or NPC or Summon
	case UNIT_MISSILE://Missile

		if (unit->dwOwnerId < 0 || unit->dwOwnerType < 0 || unit->dwOwnerType > 5)
			return 4;

		if (unit->dwType == UNIT_MONSTER && unit->dwOwnerType == UNIT_MONSTER)
			return 4;

		// Find the owner of the unit.
		UnitAny* owner = D2CLIENT_FindServerSideUnit(unit->dwOwnerId, unit->dwOwnerType);
		if (!owner || owner->dwType != unit->dwOwnerType || owner->dwUnitId != unit->dwOwnerId)
			return 4;

		return GetRelation(owner);
		break;
	}

	return 2;//Neutral
}

UnitAny* __stdcall GetClientMercUnit()
{
	UnitAny* pMerc = NULL;
	UnitAny* pPlayer = *p_D2CLIENT_PlayerUnit;
	ClientPetData* pPetData = *p_D2CLIENT_ClientPetData;
	if (pPlayer)
	{
		while (pPetData)
		{
			if (pPetData->nPetTypeId == PETTYPE_HIREABLE)
			{
				if (pPetData->nOwnerId == pPlayer->dwUnitId && pPetData->nOwnerType == UNIT_PLAYER)
				{
					int nPetUnitId = pPetData->nPetUnitId;
					if (nPetUnitId != -1)
					{
						pMerc = D2CLIENT_FindServerSideUnit(nPetUnitId, UNIT_MONSTER);
						return pMerc;
					}
				}
			}

			pPetData = pPetData->pNext;
		}
	}

	return pMerc;
}

bool IsValidMonster(UnitAny* pUnit)
{
	//Have we even been given a unit?
	if (!pUnit)
		return false;

	//Check to see if unit is dead.
	if ((pUnit->dwMode == 0) || (pUnit->dwMode == 12))
		return false;

	if ((pUnit->dwTxtFileNo == 608) && (pUnit->dwMode == 8))
		return false;

	if ((pUnit->dwTxtFileNo == 68) && (pUnit->dwMode == 14))// Ignore burrowing maggots
		return false;

	//Hide the water creepers
	if ((pUnit->dwTxtFileNo == 258 || (pUnit->dwTxtFileNo == 261)) && (pUnit->dwMode == 14))
		return false;

	DWORD badMonIds[] = { 227, 283, 326, 327, 328, 329, 330, 410, 411, 412, 413, 414, 415, 416, 366, 406,
						 351, 352, 353, 266, 408, 516, 517, 518, 519, 522, 523, 543, 543, 545 };

	for (DWORD n = 0; n < 30; n++)
	{
		if (pUnit->dwTxtFileNo == badMonIds[n])
			return false;
	}

	if (D2COMMON_GetUnitStat(pUnit, 172, 0) == 2)
		return false;

	wchar_t* name = D2CLIENT_GetUnitName(pUnit);

	if (!name || (wcscmp(name, L"an evil force") == 0) || (wcscmp(name, L"dummy") == 0) || (wcscmp(name, L"Maggot") == 0)) {
		return false;
	}

	return true;
}


bool IsGameReady() {
	UnitAny* player = D2CLIENT_GetPlayerUnit();

	return player != NULL &&
		player->pPath != NULL &&
		player->pPath->pRoom1 != NULL &&
		player->pPath->pRoom1->pRoom2 != NULL &&
		player->pPath->pRoom1->pRoom2->pLevel != NULL &&
		player->pPath->pRoom1->pRoom2->pLevel->dwLevelNo > 0 &&
		player->pAct != NULL &&
		player->pAct->pRoom1 != NULL &&
		player->pInventory != NULL &&
		player->pPath->xPos > 0 &&
		player->pPath->yPos > 0;
}

void Print(char* format, ...)
{
	va_list vaArgs;
	va_start(vaArgs, format);
	int len = _vscprintf(format, vaArgs) + 1;
	char* str = new char[len];
	vsprintf_s(str, len, format, vaArgs);
	va_end(vaArgs);

	wchar_t* wstr = new wchar_t[len];
	MultiByteToWideChar(CODE_PAGE, 0, str, -1, wstr, len);
	if (IsGameReady())
		D2CLIENT_PrintGameString(wstr, 0);
	delete[] wstr;

	delete[] str;
}

void PartyPrint(char* format, ...)
{
	va_list vaArgs;
	va_start(vaArgs, format);
	int len = _vscprintf(format, vaArgs) + 1;
	char* str = new char[len];
	vsprintf_s(str, len, format, vaArgs);
	va_end(vaArgs);

	wchar_t* wstr = new wchar_t[len];
	MultiByteToWideChar(CODE_PAGE, 0, str, -1, wstr, len);
	if (IsGameReady())
		D2CLIENT_PrintPartyString(wstr, 0);
	delete[] wstr;

	delete[] str;
}

CellFile* LoadBmpCellFile(BYTE* buf1, int width, int height)
{
	BYTE* buf2 = new BYTE[(width * height * 2) + height], * dest = buf2;

	for (int i = 0; i < height; i++) {
		BYTE* src = buf1 + (i * ((width + 3) & -4)), * limit = src + width;
		while (src < limit) {
			BYTE* start = src, * limit2 = min(limit, src + 0x7f), trans = !*src;
			do src++; while ((trans == (BYTE)!*src) && (src < limit2));
			if (!trans || (src < limit)) *dest++ = (trans ? 0x80 : 0) + (src - start);
			if (!trans) while (start < src) *dest++ = *start++;
		}
		*dest++ = 0x80;
	}

	static DWORD dc6head[] = { 6, 1, 0, 0xeeeeeeee, 1, 1, 0x1c, 0, -1, -1, 0, 0, 0, -1, -1 };
	dc6head[8] = width;
	dc6head[9] = height;
	BYTE* ret = new BYTE[dc6head[13] = sizeof(dc6head) + (dc6head[14] = dest - buf2) + 3];
	memset(memcpy2(memcpy2(ret, dc6head, sizeof(dc6head)), buf2, dc6head[14]), 0xee, 3);
	delete buf2;

	return (CellFile*)ret;
}

CellFile* LoadBmpCellFile(char* filename)
{
	BYTE* ret = 0;

	BYTE* buf1 = AllocReadFile(filename);
	BITMAPFILEHEADER* bmphead1 = (BITMAPFILEHEADER*)buf1;
	BITMAPINFOHEADER* bmphead2 = (BITMAPINFOHEADER*)(buf1 + sizeof(BITMAPFILEHEADER));
	if (buf1 && (bmphead1->bfType == 'MB') && (bmphead2->biBitCount == 8) && (bmphead2->biCompression == BI_RGB)) {
		ret = (BYTE*)LoadBmpCellFile(buf1 + bmphead1->bfOffBits, bmphead2->biWidth, bmphead2->biHeight);
	}
	delete buf1;

	return (CellFile*)ret;
}

CellFile* InitCellFile(CellFile* cf)
{
	if (cf) D2CMP_InitCellFile(cf, &cf, "?", 0, -1, "?");
	return cf;
}

void DeleteCellFile(CellFile* cf)
{
	if (cf) {
		D2CMP_DeleteCellFile(cf);
		delete cf;
	}
}

DWORD GetDistanceSquared(DWORD x1, DWORD y1, DWORD x2, DWORD y2) {
	return (DWORD)sqrt((double)(((x1 - x2) * (x1 - x2)) + ((y1 - y2) * (y1 - y2))));
}

bool GetSkill(WORD wSkillId)
{
	if (!D2CLIENT_GetPlayerUnit())
		return 0;

	for (Skill* pSkill = D2CLIENT_GetPlayerUnit()->pInfo->pFirstSkill; pSkill; pSkill = pSkill->pNextSkill)
		if (pSkill->pSkillInfo->wSkillId == wSkillId)
			return 1;//D2COMMON_GetSkillLevel(D2CLIENT_GetPlayerUnit(), pSkill, TRUE);

	return 0;
}

bool SetSkill(WORD wSkillId, bool Left)
{
	if (!D2CLIENT_GetPlayerUnit())
		return 0;

	BYTE PutSkill[9] = { 0x3c, 0x00, 0x00, 0x00, 0x00, 0xFF, 0xFF, 0xFF, 0xFF };
	if (GetSkill(wSkillId))
	{
		*(WORD*)&PutSkill[1] = wSkillId;
		if (Left)
			*(BYTE*)&PutSkill[4] = 0x80;
		D2NET_SendPacket(9, 0, PutSkill);
	}
	else return 0;

	return 1;
}



bool CastOnMap(WORD x, WORD y, bool Left) {
	LPBYTE aPacket = new BYTE[5];	//create packet
	*(BYTE*)&aPacket[0] = Left ? (BYTE)0x08 : (BYTE)0x0F;	//casting with left or right?
	*(WORD*)&aPacket[1] = x;	//x
	*(WORD*)&aPacket[3] = y;	//y
	D2NET_SendPacket(5, 0, aPacket);

	delete[] aPacket;	//clearing up data

	return 1;
}

bool RunTo(WORD x, WORD y) {
	LPBYTE aPacket = new BYTE[5];	//create packet
	*(BYTE*)&aPacket[0] = 0x03;
	*(WORD*)&aPacket[1] = x;	//x
	*(WORD*)&aPacket[3] = y;	//y
	D2NET_SendPacket(5, 0, aPacket);

	delete[] aPacket;	//clearing up data

	return 1;
}

bool SendSyncMsg() {
	LPBYTE aPacket = new BYTE[11];	//create packet
	*(BYTE*)&aPacket[0] = 0x14;
	*(BYTE*)&aPacket[1] = 0x00;
	*(BYTE*)&aPacket[2] = 0x00;
	*(BYTE*)&aPacket[3] = 0x3A; //:
	*(BYTE*)&aPacket[4] = 0x73; //s
	*(BYTE*)&aPacket[5] = 0x79; //y
	*(BYTE*)&aPacket[6] = 0x6E; //n
	*(BYTE*)&aPacket[7] = 0x63; //c
	*(BYTE*)&aPacket[8] = 0x00;
	*(BYTE*)&aPacket[9] = 0x00;
	*(BYTE*)&aPacket[10] = 0x00;
	D2NET_SendPacket(11, 0, aPacket);

	delete[] aPacket;	//clearing up data

	return 1;
}

bool Interact(DWORD UnitId, DWORD UnitType) {
	LPBYTE aPacket = new BYTE[9];
	*(BYTE*)&aPacket[0] = (BYTE)0x13;
	*(DWORD*)&aPacket[1] = UnitType;
	*(DWORD*)&aPacket[5] = UnitId;
	D2NET_SendPacket(9, 1, aPacket);

	delete[] aPacket;

	return 1;
}

// D2BS-style ClickMap — calls D2CLIENT_ClickMap directly on the game thread.
// dwClickType: 1=left, 2=right click
// wX, wY: world coordinates
// bShift: TRUE for shift-click (stand still)
// pUnit: target unit (or nullptr for location click)
bool ClickMap(DWORD dwClickType, int wX, int wY, BOOL bShift, UnitAny* pUnit) {
    UnitAny* pPlayer = D2CLIENT_GetPlayerUnit();
    if (!pPlayer || !pPlayer->pPath) return false;

    long clickX = wX;
    long clickY = wY;

    // If targeting a unit, use its position
    if (pUnit) {
        clickX = D2CLIENT_GetUnitX(pUnit);
        clickY = D2CLIENT_GetUnitY(pUnit);
    }

    // Convert world coords to absolute screen coords
    D2COMMON_MapToAbsScreen(&clickX, &clickY);

    // Subtract viewport offset — D2BS uses *p_D2CLIENT_ViewportX/Y
    // which maps to D2CLIENT_Offset (a POINT)
    // Use GetMouseXOffset/YOffset as safer alternative
    clickX -= D2CLIENT_GetMouseXOffset();
    clickY -= D2CLIENT_GetMouseYOffset();

    // Save original mouse position
    DWORD oldMouseX = *p_D2CLIENT_MouseX;
    DWORD oldMouseY = *p_D2CLIENT_MouseY;

    // Zero mouse position (D2BS pattern — prevents game from using real cursor pos)
    *p_D2CLIENT_MouseX = 0;
    *p_D2CLIENT_MouseY = 0;

    __try {
        // Call the game's own click handler
        // Type: 0x08 = always run, 0x0C = shift (stand still)
        D2CLIENT_ClickMap(dwClickType, (DWORD)clickX, (DWORD)clickY, bShift ? 0x0C : 0x08);
    } __except(EXCEPTION_EXECUTE_HANDLER) {
        *p_D2CLIENT_MouseX = oldMouseX;
        *p_D2CLIENT_MouseY = oldMouseY;
        return false;
    }

    // Restore mouse position
    *p_D2CLIENT_MouseX = oldMouseX;
    *p_D2CLIENT_MouseY = oldMouseY;

    return true;
}


std::string GetItemCode(const char (&code)[4]) {
    size_t length = 4;
    while (length && (code[length - 1] == ' ' || code[length - 1] == '\0')) --length;
    return std::string(code, length);
}

std::string GetItemName(UnitAny* item) {
	wchar_t buffer[256] = L"";
	D2CLIENT_GetItemName(item, buffer, 256);
	return WideToAnsi(buffer);
}

bool IsTown(DWORD levelId) {
	switch (levelId) {
	case 1:
	case 40:
	case 75:
	case 103:
	case 109:
		return true;
	}
	return false;
}


DWORD GetPlayerArea() {
	UnitAny* player = D2CLIENT_GetPlayerUnit();
	if (!IsGameReady())
		return 0;
	return player->pPath->pRoom1->pRoom2->pLevel->dwLevelNo;
}

int32_t __fastcall UTILITY_CalcPercent(int32_t nValue, double nPercent, uint32_t nBase)
{
	double dResult = (double)((double)nValue * nPercent) / (double)(max(nBase, 1));
	if (dResult > INT_MAX)
	{
		return INT_MAX;
	}
	return (int32_t)dResult;
}

wchar_t* GetTblEntryByIndex(int nIndex, int nOffset)
{
	int nEntryIndex = nIndex + nOffset;
	return D2LANG_GetLocaleText(nEntryIndex);
}

SkillsTxt* __fastcall GetSkillRecord(int nSkill)
{
	sgptDataTable* pDataTable;
	pDataTable = *p_D2COMMON_sgptDataTable;

	if (!pDataTable || nSkill < 0 || pDataTable->dwSkillsRecs <= nSkill)
	{
		return 0;
	}

	if (!pDataTable->pSkillsTxt)
	{
		return 0;
	}

	return &(pDataTable->pSkillsTxt[nSkill]);
}

int __stdcall GetMasteryStat(UnitAny* pUnit, int nStatId, int nSkill)
{
	if (pUnit && pUnit->pInventory)
	{
		Skill* pSkill = GetSkillFromUnitBySkillId(pUnit, nSkill);
		if (pSkill)
		{
			Skill* pRightSkill = D2COMMON_10507_UNITS_GetRightSkill(pUnit);
			int nRightSkill = 0;
			if (pRightSkill && pRightSkill->pSkillInfo)
			{
				nRightSkill = pRightSkill->pSkillInfo->wSkillId;
			}

			int nSkillLevel = D2COMMON_GetSkillLevel(pUnit, pSkill, TRUE);
			SkillsTxt* pSkillsTxt = GetSkillRecord(nSkill);
			SkillsTxt* pRightSkillsTxt = GetSkillRecord(nRightSkill);
			UnitAny* pItem = D2COMMON_GetLeftHandWeapon(pUnit->pInventory);
			if (pSkillsTxt && pRightSkill && pRightSkillsTxt)
			{
				int nItemType = pSkillsTxt->wPassiveiType;
				int nRightSkillItemType = pRightSkillsTxt->wITypeA1;
				if (nItemType <= 0)
				{
					return 0;
				}

				int nStatValue = 0;
				int nMasteryValue = 0;
				switch (nStatId)
				{
				case STAT_CRUSHINGBLOW:
				{
					if (nSkill == SKILL_TWOHANDMASTERY)
					{
						nStatValue = D2COMMON_10786_SKILLS_EvaluateSkillFormula(pUnit, pSkillsTxt->dwPassiveCalc3, nSkill, nSkillLevel);
						nMasteryValue = 0;
					}
				}
					break;
				case STAT_CRUSHINGBLOW_EFFICIENCY:
				{
					if (nSkill == SKILL_TWOHANDMASTERY)
					{
						nStatValue = D2COMMON_10786_SKILLS_EvaluateSkillFormula(pUnit, pSkillsTxt->dwPassiveCalc4, nSkill, nSkillLevel);
						nMasteryValue = 0;
					}
				}
					break;
				case STAT_CRITICALSTRIKE:
				{
					if (((nSkill == SKILL_ONEHANDMASTERY && D2COMMON_11034_ITEMS_CheckItemTypes(nRightSkillItemType, ITEM_TYPE_WEAPON) && !D2COMMON_11034_ITEMS_CheckItemTypes(nRightSkillItemType, ITEM_TYPE_MISSILE_WEAPON) && !D2COMMON_11034_ITEMS_CheckItemTypes(nRightSkillItemType, ITEM_TYPE_THROWN_WEAPON)) || nRightSkillItemType <= 0) ||
						(nSkill == SKILL_CLAWANDDAGGERMASTERY && D2COMMON_11034_ITEMS_CheckItemTypes(ITEM_TYPE_HAND_TO_HAND, nRightSkillItemType)) ||
						(nSkill == SKILL_THROWINGMASTERY && D2COMMON_11034_ITEMS_CheckItemTypes(nRightSkillItemType, ITEM_TYPE_THROWN_WEAPON)))
					{
						nStatValue = D2COMMON_10786_SKILLS_EvaluateSkillFormula(pUnit, pSkillsTxt->dwPassiveCalc3, nSkill, nSkillLevel);
						nMasteryValue = nStatValue;
					}
				}
					break;
				case STAT_CRITICALSTRIKE_MULTIPLIER:
				{
					if (nSkill == SKILL_JAVELINANDSPEARMASTERY)
					{
						nStatValue = D2COMMON_10786_SKILLS_EvaluateSkillFormula(pUnit, pSkillsTxt->dwPassiveCalc2, nSkill, nSkillLevel);
						nMasteryValue = 0;
					}
				}
					break;
				case STAT_PIERCE:
				{
					if (nSkill == SKILL_THROWINGMASTERY)
					{
						nStatValue = D2COMMON_10786_SKILLS_EvaluateSkillFormula(pUnit, pSkillsTxt->dwPassiveCalc4, nSkill, nSkillLevel);
						nMasteryValue = 0;
					}
				}
					break;
				default:
					break;
				}

				// Allow one handed melee stats to apply to two handed weapons if wielded by a barb
				if (pItem && (D2COMMON_IsMatchingType(pItem, nItemType) ||
					(D2COMMON_UnitCanDualWield(pUnit) && nItemType == ITEM_TYPE_ONEHANDED_MELEE_WEAPON && D2COMMON_IsMatchingType(pItem, ITEM_TYPE_TWOHANDED_MELEE_WEAPON))))
				{
					if (nItemType == ITEM_TYPE_TWOHANDED_MELEE_WEAPON)
					{
						int nBodyLoc = D2COMMON_ItemGetBodyLocation(pItem);
						UnitAny* pSecondaryWeapon = D2COMMON_GetItemByBodyLoc(pUnit->pInventory, ((nBodyLoc & 0xFF) == 4) + 4);
						if (pSecondaryWeapon && pSecondaryWeapon != pItem)
						{
							if (nStatId == STAT_CRUSHINGBLOW || nStatId == STAT_CRUSHINGBLOW_EFFICIENCY || nStatId == STAT_CRITICALSTRIKE_MULTIPLIER)
							{
								return -nStatValue;
							}
							else
							{
								return 0;
							}
						}
					}
					else if (nItemType == ITEM_TYPE_ONEHANDED_MELEE_WEAPON)
					{
						int nBodyLoc = D2COMMON_ItemGetBodyLocation(pItem);
						UnitAny* pSecondaryWeapon = D2COMMON_GetItemByBodyLoc(pUnit->pInventory, ((nBodyLoc & 0xFF) == 4) + 4);
						if ((D2COMMON_IsMatchingType(pItem, ITEM_TYPE_TWOHANDED_MELEE_WEAPON) && !pSecondaryWeapon) || (pSecondaryWeapon && pSecondaryWeapon == pItem))
						{
							if (nStatId == STAT_CRUSHINGBLOW || nStatId == STAT_CRUSHINGBLOW_EFFICIENCY || nStatId == STAT_CRITICALSTRIKE_MULTIPLIER)
							{
								return -nStatValue;
							}
							else
							{
								return 0;
							}
						}
					}

					return nMasteryValue;
				}
				else
				{
					if (nStatId == STAT_PIERCE)
					{
						return -nStatValue;
					}
					else
					{
						return 0;
					}
				}
			}
		}
	}

	return 0;
}

Skill* __stdcall GetSkillFromUnitBySkillId(UnitAny* pUnit, int nSkillId)
{
	if (pUnit == NULL)
	{
		return NULL;
	}

	Skill* pSkill = D2COMMON_GetStartSkill(pUnit);
	while (pSkill)
	{
		if (pSkill->pSkillInfo && pSkill->pSkillInfo->wSkillId == nSkillId)
		{
			return pSkill;
		}
		pSkill = pSkill->pNextSkill;
	}
	return NULL;
}
