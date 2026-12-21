#include "Patch.h"
#include "D2Version.h"
std::vector<Patch*> Patch::Patches;

Patch::Patch(PatchType type, Dll dll, Offsets offsets, int function, int length) 
: type(type), dll(dll), offsets(offsets), function(function), length(length) {
	oldCode = new BYTE[length];
	injected = false;
	Patches.push_back(this);
}

int Patch::GetDllOffset(Dll dll, int offset) {
	const char* szDlls[] = {"D2CLIENT.dll", "D2COMMON.dll", "D2GFX.dll", "D2LANG.dll",
							"D2WIN.dll", "D2NET.dll", "D2GAME.dll", "D2LAUNCH.dll",
							"FOG.dll", "BNCLIENT.dll", "STORM.dll", "D2CMP.dll", "D2MULTI.dll", "D2MCPCLIENT.dll", "D2CMP.dll", "D2SOUND.dll"};
	//Attempt to get the module of the given DLL
	HMODULE hModule = GetModuleHandle(szDlls[dll]);

	//If DLL hasn't been loaded, then load it up!
	if (!hModule) {
		hModule = LoadLibrary(szDlls[dll]);
	}

	//If the DLL isn't there, or failed to load, return.
	if (!hModule)
		return false;

	//Check if it is an ordinal, if so, get the proper address.
	if (offset  < 0)
		return (DWORD)GetProcAddress(hModule, (LPCSTR)(-offset));

	//If just regular offset, add the two and be done!
	return ((DWORD)hModule) + offset;
}

bool Patch::WriteBytes(const BYTE* bytes) {
	DWORD previous;
	if (!VirtualProtect(site, length, PAGE_EXECUTE_READWRITE, &previous))
		return false;
	// Preserve the first protection if rollback finds the page still writable.
	if (!originalProtection) originalProtection = previous;
	const bool copied = memcpy_s(site, length, bytes, length) == 0;
	const bool restored = VirtualProtect(site, length, originalProtection, &previous) != FALSE;
	const bool flushed = FlushInstructionCache(GetCurrentProcess(), site, length) != FALSE;
	return copied && restored && flushed;
}

bool Patch::Install() {
	if (IsInstalled()) return true;
	if (originalProtection) return false; // Incomplete rollback: preserve oldCode.

	// Select an offset based on D2 version
	int offset = *(&offsets._113c + D2Version::GetGameVersionID());

	//Get the proper address that we are patching
	int address = GetDllOffset(dll, offset);

	// VirtualProtect reports only the first page's protection.
	site = reinterpret_cast<void*>(address);
	MEMORY_BASIC_INFORMATION region{};
	if (!site || !VirtualQuery(site, &region, sizeof(region))) return false;
	const SIZE_T position = reinterpret_cast<SIZE_T>(site) - reinterpret_cast<SIZE_T>(region.BaseAddress);
	const SIZE_T size = static_cast<SIZE_T>(length);
	SIZE_T read = 0;
	if (size > region.RegionSize - position ||
		!ReadProcessMemory(GetCurrentProcess(), site, oldCode, size, &read) || read != size)
		return false;

	std::vector<BYTE> code(size, 0x90);

	if (type != NOP) {
		//Set the opcode
		code[0] = type;

		//Set the address to redirect to
		if (type == Call || type == Jump) {
			*(DWORD*)&code[1] = function - (address + 5);
		} else {
			code[1] = function;
		}
	}

	if (!WriteBytes(code.data())) {
		Remove();
		return false;
	}
	injected = true;
	return true;
}

bool Patch::Remove() {
	if (!originalProtection) return true;
	injected = false;
	if (!WriteBytes(oldCode)) {
		OutputDebugStringA("Native lab could not restore patch bytes, protection or instruction cache\n");
		return false;
	}
	originalProtection = 0;
	return true;
}
