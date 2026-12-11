// Included once by BH.cpp. The stock D2Client 9F830 confirm chooses quest
// packets 44/38 (45FB0); S14 ProjectDiablo 2F1AF0 loads desecratepanel only
// for object class 621. Neither is a generic slot. Leave both paths alone.
#include "Constants.h"
#include "D2Stubs.h"
#include "ServerSpawns.h"
#include <atomic>
#include <mutex>
#include <cstdio>

namespace RoguelikeImbuePanel {
namespace {
constexpr DWORD noItem = 0xffffffffu;
struct Slot { DWORD id = noItem, x = 0, y = 0; };
enum class Button { None, Select, Clear, Confirm, Cancel };
struct Click { Button button = Button::None; DWORD id = noItem; };
struct Panel {
    DWORD player = 0, altar = 0, token = 0;
    bool active = false, pending = false, permit = false, success = false;
    bool ready = false, rendered = false;
    Slot slot;
    wchar_t label[128]{};
    char message[256]{};
    Click pressed, next;
} panel;
std::mutex panelMutex;
std::atomic<bool> needsFrame{false};
// Window-thread input uses only published virtual-screen coordinates and a GUID;
// never dereference an engine unit or perform an inventory operation there.
int originX, originY, halfWidth, hoverX, hoverY;
unsigned revision = 0;
DWORD hoverId = noItem;
HWND window = nullptr;
HHOOK mouseHook = nullptr;
DWORD presented = 0, area = 0;
bool openedBag = false;

void Note(const char* text) { strncpy_s(panel.message, text, _TRUNCATE); ++revision; }
void End() {
    panel.active = panel.pending = panel.permit = false;
    panel.pressed = panel.next = {};
    panel.slot = {};
}
UnitAny* BackpackItem(UnitAny* player, DWORD id) {
    if (!player || !player->pInventory || id == noItem) return nullptr;
    for (auto* item = D2COMMON_GetItemFromInventory(player->pInventory); item;
         item = D2COMMON_GetNextItemFromInventory(item)) {
        if (item->dwUnitId != id || item->dwType != UNIT_ITEM) continue;
        const auto* data = item->pItemData;
        return data && item->pItemPath && data->pOwnerInventory == player->pInventory &&
            item->dwMode == ITEM_MODE_INV_STASH_CUBE_STORE && data->NodePage == NODEPAGE_STORAGE &&
            data->ItemLocation == STORAGE_INVENTORY ? item : nullptr;
    }
    return nullptr;
}

// All player input, including the lab client probe, meets here on the client
// thread. Placement takes no ownership. Only Confirm arms the server permit.
bool Activate(DWORD token, DWORD altar, Click click) {
    std::unique_lock<std::mutex> lock(panelMutex);
    if (!panel.active || panel.token != token || panel.altar != altar || !panel.ready) return false;
    if (panel.pending && (click.button != Button::Cancel || !panel.permit)) return false;
    if (click.button == Button::Cancel) { End(); Note("Cancelled. Your item was not changed."); return true; }
    if (click.button == Button::Clear) { panel.slot = {}; Note("Choose an item from your backpack."); return true; }
    UnitAny* player = D2CLIENT_GetPlayerUnit();
    if (!player || player->dwUnitId != panel.player || D2CLIENT_GetCursorItem()) {
        Note("Place the item in your backpack first."); return false;
    }
    const bool select = click.button == Button::Select;
    UnitAny* item = BackpackItem(player, select ? click.id : panel.slot.id);
    if (!item) { panel.slot = {}; Note("Select an item stored in your backpack."); return false; }
    const Slot slot{item->dwUnitId, item->pItemPath->dwPosX, item->pItemPath->dwPosY};
    if (select) {
        panel.slot = slot;
        wchar_t name[256]{};
        D2CLIENT_GetItemName(item, name, _countof(name));
        name[_countof(name) - 1] = 0;
        name[wcscspn(name, L"\r\n")] = L'\0';
        wcsncpy_s(panel.label, *name ? name : L"Selected backpack item", _TRUNCATE);
        Note("Imbue replaces all previous properties.");
        return true;
    }
    if (click.button != Button::Confirm) return false;
    if (slot.x != panel.slot.x || slot.y != panel.slot.y) {
        panel.slot = {}; Note("The item moved. Select it again."); return false;
    }
    BYTE packet[96] = {0x15, 1, 0};
    const int length = sprintf_s(reinterpret_cast<char*>(packet + 3), sizeof(packet) - 5,
        "run imbue %lu %lu %lu %lu %lu", token, altar, slot.id, slot.x, slot.y);
    if (length < 0) return false;
    panel.pending = panel.permit = true;
    Note("Imbuing...");
    lock.unlock(); // The offline server can acknowledge synchronously.
    if (D2NET_SendPacket(length + 6, 0, packet)) return true;
    lock.lock();
    if (panel.token != token || !panel.permit) return true; // Already received.
    panel.permit = panel.pending = false;
    Note("Could not send the request. Try again.");
    return false;
}

constexpr int width = 296, height = 226;
constexpr RECT slotBox{14, 65, width - 14, 111};
constexpr RECT confirmBox{14, 185, 143, 212}, cancelBox{153, 185, width - 14, 212};
bool Inside(const RECT& r, int x, int y) {
    return x >= r.left && x < r.right && y >= r.top && y < r.bottom;
}
Click Target(int x, int y) {
    if (x >= halfWidth) return {Button::Select, (x == hoverX && y == hoverY) ? hoverId : noItem};
    x -= originX; y -= originY;
    if (Inside(slotBox, x, y)) return {Button::Clear};
    if (Inside(confirmBox, x, y)) return {Button::Confirm};
    if (Inside(cancelBox, x, y)) return {Button::Cancel};
    return {};
}
LRESULT CALLBACK FilterMessage(int code, WPARAM removed, LPARAM param) {
    if (code == HC_ACTION && removed == PM_REMOVE) {
        auto* msg = reinterpret_cast<MSG*>(param);
        std::lock_guard<std::mutex> lock(panelMutex);
        if (panel.active && msg->hwnd == window) {
            const UINT m = msg->message;
            if (m == WM_LBUTTONDOWN || m == WM_LBUTTONUP) {
                const Click hit = Target(**Var_D2CLIENT_MouseX(), **Var_D2CLIENT_MouseY());
                if (m == WM_LBUTTONDOWN) panel.pressed = hit;
                else {
                    if (panel.next.button == Button::None && panel.pressed.button == hit.button &&
                        panel.pressed.id == hit.id) panel.next = hit;
                    panel.pressed = {};
                }
            }
            if (m == WM_KEYUP && msg->wParam == VK_ESCAPE) panel.next = {Button::Cancel};
            // Consume the entire native down/up gesture; nothing gets picked up,
            // dropped, equipped, used, or issued as a world movement command.
            if ((m >= WM_MOUSEFIRST && m <= WM_MOUSELAST && m != WM_MOUSEMOVE) ||
                (m >= WM_KEYFIRST && m <= WM_KEYLAST && m != WM_SYSKEYDOWN && m != WM_SYSKEYUP))
                msg->message = WM_NULL;
        }
    }
    return CallNextHookEx(nullptr, code, removed, param);
}

void ClosePresentation(bool restoreBag = true) {
    if (mouseHook) UnhookWindowsHookEx(mouseHook);
    mouseHook = nullptr;
    if (restoreBag && openedBag && D2CLIENT_GetPlayerUnit() && D2CLIENT_GetUIState(UI_INVENTORY))
        D2CLIENT_SetUIVar(UI_INVENTORY, 1, 0);
    openedBag = false;
    presented = 0;
}
bool Present(DWORD token) {
    HWND hwnd = D2GFX_GetHwnd();
    DWORD process = 0;
    const DWORD thread = GetWindowThreadProcessId(hwnd, &process);
    if (!thread || process != GetCurrentProcessId()) return false;
    { std::lock_guard<std::mutex> lock(panelMutex); window = hwnd; }
    mouseHook = SetWindowsHookExA(WH_GETMESSAGE, FilterMessage, BH::instance, thread);
    if (!mouseHook) return false;
    presented = token;
    area = GetPlayerArea();
    openedBag = !D2CLIENT_GetUIState(UI_INVENTORY);
    if (openedBag) D2CLIENT_SetUIVar(UI_INVENTORY, 0, 0);
    const bool available = D2CLIENT_GetUIState(UI_INVENTORY) != 0;
    std::lock_guard<std::mutex> lock(panelMutex);
    panel.ready = available && panel.active && panel.token == token;
    return panel.ready;
}
void Box(const RECT& r, int ox, int oy, int edge) {
    const int left = ox + r.left, top = oy + r.top, right = ox + r.right, bottom = oy + r.bottom;
    D2GFX_DrawRectangle(left, top, right, bottom, edge, 5);
    D2GFX_DrawRectangle(left + 1, top + 1, right - 1, bottom - 1, 0, 5);
}
template <size_t N>
void FitLines(const wchar_t* text, int available, wchar_t (&rows)[N][128]) {
    for (auto& line : rows) {
        line[0] = 0;
        if (!*text) continue;
        size_t count = 0, space = 0;
        while (text[count] && count + 1 < _countof(line)) {
            line[count] = text[count];
            line[count + 1] = 0;
            DWORD pixels = 0, file = 0;
            D2WIN_GetTextWidthFileNo(line, &pixels, &file);
            if (pixels > static_cast<DWORD>(available)) break;
            if (line[count] == L' ') space = count;
            ++count;
        }
        if (text[count] && space) count = space;
        if (!count) return;
        line[count] = 0;
        text += count;
        while (*text == L' ') ++text;
    }
}
} // namespace

// Server hooks publish only local, guarded identities; engine UI and packet
// APIs are called exclusively by the client. No cross-thread engine pointers.
void Open(DWORD player, DWORD altar, DWORD token) {
    std::lock_guard<std::mutex> lock(panelMutex);
    if (!token || (panel.active && panel.token == token)) return;
    panel = {};
    panel.active = true; panel.player = player; panel.altar = altar; panel.token = token;
    Note("Choose an item from your backpack.");
    needsFrame.store(true, std::memory_order_release);
}
bool ConsumeSubmission(DWORD token, DWORD altar, DWORD item, DWORD x, DWORD y) {
    std::lock_guard<std::mutex> lock(panelMutex);
    if (!panel.active || !panel.pending || !panel.permit || panel.token != token ||
        panel.altar != altar || panel.slot.id != item || panel.slot.x != x || panel.slot.y != y)
        return false;
    panel.permit = false;
    return true;
}
void Result(DWORD token, bool success, const char* message) {
    std::lock_guard<std::mutex> lock(panelMutex);
    if (!panel.active || !panel.pending || panel.token != token) return;
    panel.pending = panel.permit = false;
    panel.success = success;
    Note(message);
    if (success) End();
}
void Invalidate() {
    std::lock_guard<std::mutex> lock(panelMutex);
    if (panel.active) { End(); Note("The altar is no longer available."); }
}

void Tick() {
    if (!needsFrame.load(std::memory_order_acquire)) return;
    DWORD token, altar, playerId;
    Click click;
    bool success;
    {
        std::lock_guard<std::mutex> lock(panelMutex);
        token = panel.active ? panel.token : 0; altar = panel.altar; playerId = panel.player;
        click = panel.next; panel.next = {}; success = panel.success;
        if (!token) needsFrame.store(false, std::memory_order_release);
    }
    if (presented && presented != token) ClosePresentation();
    if (!token) {
        if (success && D2CLIENT_GetPlayerUnit()) {
            wchar_t message[] = L"Imbued! Your new rare item is in your backpack.";
            D2CLIENT_PrintGameString(message, Gold);
        }
        return;
    }
    UnitAny* player = D2CLIENT_GetPlayerUnit();
    if (!player || player->dwUnitId != playerId || (!presented && !Present(token)) ||
        GetPlayerArea() != area || !D2CLIENT_GetUIState(UI_INVENTORY)) {
        Invalidate(); return;
    }
    if (click.button != Button::None) Activate(token, altar, click);
}
void Draw() {
    if (!needsFrame.load(std::memory_order_acquire) || !presented) return;
    const int hw = static_cast<int>(**Var_D2CLIENT_ScreenSizeX()) / 2;
    const int x = (hw - width) / 2, y = (static_cast<int>(**Var_D2CLIENT_ScreenSizeY()) - height) / 2;
    const int mx = **Var_D2CLIENT_MouseX(), my = **Var_D2CLIENT_MouseY();
    const UnitAny* hovered = **Var_D2CLIENT_SelectedInvItem();
    static unsigned drawnRevision = 0;
    static wchar_t names[1][128]{}, notes[4][128]{};
    static wchar_t heading[64]{};
    bool pending, selected, canCancel;
    const DWORD font = D2WIN_SetTextSize(D2FONT_FONT8);
    {
        std::lock_guard<std::mutex> lock(panelMutex);
        if (!panel.active || panel.token != presented) { D2WIN_SetTextSize(font); return; }
        panel.rendered = true;
        originX = x; originY = y; halfWidth = hw; hoverX = mx; hoverY = my;
        hoverId = hovered && hovered->dwType == UNIT_ITEM ? hovered->dwUnitId : noItem;
        pending = panel.pending; selected = panel.slot.id != noItem;
        canCancel = !panel.pending || panel.permit;
        if (drawnRevision != revision) {
            wchar_t message[256]{};
            MultiByteToWideChar(CP_UTF8, 0, panel.message, -1, message, _countof(message));
            if (selected) swprintf_s(heading, L"Offering - Backpack (%lu, %lu)", panel.slot.x + 1, panel.slot.y + 1);
            else wcscpy_s(heading, L"Offering");
            FitLines(selected ? panel.label : L"Empty", width - 44, names);
            FitLines(message, width - 28, notes);
            drawnRevision = revision;
        }
    }
    Box({0, 0, width, height}, x, y, 0xA8);
    D2WIN_DrawText(L"Imbue Altar", x + 14, y + 23, Gold, 0);
    D2WIN_DrawText(L"Select one item from your backpack.", x + 14, y + 45, White, 0);
    Box(slotBox, x, y, selected ? 0xA8 : 0x76);
    D2WIN_DrawText(heading, x + 22, y + 80, Gold, 0);
    D2WIN_DrawText(names[0], x + 22, y + 100, selected ? White : Grey, 0);
    for (int row = 0; row < 4 && *notes[row]; ++row)
        D2WIN_DrawText(notes[row], x + 14, y + 132 + row * 12, Tan, 0);
    Box(confirmBox, x, y, !pending && selected ? 0xA8 : 0x76);
    Box(cancelBox, x, y, 0x76);
    D2WIN_DrawText(L"Imbue", x + 54, y + 203, selected && !pending ? Gold : Grey, 0);
    D2WIN_DrawText(L"Cancel", x + 193, y + 203, canCancel ? White : Grey, 0);
    D2WIN_SetTextSize(font);
}
void __declspec(naked) DrawIntercept() {
    __asm {
        pushfd
        pushad
        call Draw
        popad
        popfd
        lea esp, [esp + 4] // CALL's return; reproduce the six overwritten epilogue bytes
        pop esi
        pop ebx
        pop ecx
        ret 4
    }
}
void Shutdown() { Invalidate(); ClosePresentation(false); } // May be outside the client thread.
void OutOfGame() {
    if (!needsFrame.load(std::memory_order_acquire)) return;
    Invalidate();
    Tick();
}

nlohmann::json Probe(const nlohmann::json& args) {
    const auto field = [&](const char* key, DWORD& out) {
        if (!args.contains(key) || !args[key].is_number_unsigned()) return false;
        const auto n = args[key].get<std::uint64_t>();
        if (n > 0xffffffffu) return false;
        out = static_cast<DWORD>(n); return true;
    };
    const bool actionString = args.is_object() && args.contains("action") && args["action"].is_string();
    const std::string action = actionString ? args["action"].get<std::string>() : "";
    bool ok = action == "status";
    DWORD token, altar, item = noItem;
    if (!ok && field("visit_token", token) && field("object_id", altar)) {
        if (action == "select" && field("item_id", item)) ok = Activate(token, altar, {Button::Select, item});
        if (action == "confirm") ok = Activate(token, altar, {Button::Confirm});
        if (action == "cancel") ok = Activate(token, altar, {Button::Cancel});
    }
    std::lock_guard<std::mutex> lock(panelMutex);
    return {{"ok", ok}, {"active", panel.active}, {"object_id", panel.altar}, {"visit_token", panel.token},
        {"has_item", panel.slot.id != noItem}, {"item_id", panel.slot.id == noItem ? 0u : panel.slot.id},
        {"input_ready", panel.active && panel.ready}, {"rendered", panel.rendered},
        {"pending", panel.pending}, {"success", panel.success}, {"message", panel.message}};
}
} // namespace RoguelikeImbuePanel

nlohmann::json ServerSpawns::ImbuePanelAction(const nlohmann::json& args) {
    return RoguelikeImbuePanel::Probe(args);
}
