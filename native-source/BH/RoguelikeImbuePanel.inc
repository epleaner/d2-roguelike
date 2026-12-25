// Use the S14 Horadric receptacle renderer, not its quest transaction.
// D2Client+9F830 submits packets 44/38; PD2's class 621 consumes a desecration.
// Only the run-owned altar may commit an offering.
#include "Constants.h"
#include "D2Stubs.h"
#include "ServerSpawns.h"
#include <atomic>
#include <mutex>
#include <cstdio>
#include <utility>

namespace RoguelikeImbuePanel {
namespace {
constexpr DWORD noItem = 0xffffffffu;
struct Slot { DWORD id = noItem, x = 0, y = 0; };
enum class Button { None, Pick, Place, Select, Confirm, Cancel };
struct Click { Button button = Button::None; DWORD id = noItem; };
struct Panel {
    DWORD player = 0, altar = 0, token = 0;
    bool active = false, pending = false, permit = false, success = false;
    bool ready = false, rendered = false;
    Slot held, slot;
    char message[256]{};
    Click pressed, next;
} panel;
std::mutex panelMutex;
std::atomic<bool> needsFrame{false};
// Window-thread input uses only published virtual-screen coordinates and a GUID;
// never dereference an engine unit or perform an inventory operation there.
int halfWidth, hoverX, hoverY;
BYTE* client = nullptr;
DWORD hoverId = noItem;
HWND window = nullptr;
HHOOK mouseHook = nullptr;
DWORD presented = 0, area = 0;
bool openedBag = false;

void Note(const char* text) { strncpy_s(panel.message, text, _TRUNCATE); }
void End() {
    panel.active = panel.pending = panel.permit = false;
    panel.pressed = panel.next = {};
    panel.held = panel.slot = {};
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

bool Offer(Click click) {
    // The cursor and receptacle preview the original. Nothing leaves its cell
    // until the server revalidates that exact item at confirmation.
    if (click.button == Button::Place) {
        if (panel.held.id == noItem && panel.slot.id == noItem) return false;
        std::swap(panel.held, panel.slot);
        Note(panel.held.id != noItem ? "Place the item in the slot." :
            "The Hellforge replaces all previous properties.");
        return true;
    }
    if (click.button == Button::Pick && panel.held.id != noItem) {
        panel.held = {};
        Note("Choose an item from your backpack.");
        return true;
    }
    UnitAny* player = D2CLIENT_GetPlayerUnit();
    if (!player || player->dwUnitId != panel.player || D2CLIENT_GetCursorItem()) {
        Note("Place the item in your backpack first."); return false;
    }
    UnitAny* item = BackpackItem(player, click.id);
    if (!item || click.id == panel.slot.id) return false;
    Slot& target = click.button == Button::Pick ? panel.held : panel.slot;
    target = {click.id, item->pItemPath->dwPosX, item->pItemPath->dwPosY};
    Note(click.button == Button::Pick ? "Place the item in the slot." :
        "The Hellforge replaces all previous properties.");
    return true;
}

// Only explicit confirmation can issue a one-use server permit.
bool Activate(DWORD token, DWORD altar, Click click) {
    std::unique_lock<std::mutex> lock(panelMutex);
    if (!panel.active || panel.token != token || panel.altar != altar || !panel.ready) return false;
    if (panel.pending && (click.button != Button::Cancel || !panel.permit)) return false;
    if (click.button == Button::Cancel) { End(); Note("Cancelled. Your item was not changed."); return true; }
    if (click.button != Button::Confirm) return Offer(click);
    const Slot slot = panel.slot;
    if (panel.held.id != noItem || slot.id == noItem || D2CLIENT_GetCursorItem()) return false;
    UnitAny* player = D2CLIENT_GetPlayerUnit();
    if (!player || player->dwUnitId != panel.player) return false;
    UnitAny* item = BackpackItem(player, slot.id);
    if (!item || slot.x != item->pItemPath->dwPosX || slot.y != item->pItemPath->dwPosY) {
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

// D2Client+9F460 draws the socket and both buttons in virtual coordinates.
// Read the live layout so the controls track the game's resolution adjustments.
constexpr RECT socketBox{123, 106, 212, 221}; // D2Client+A03AE and PD2+2C0FF0.
RECT confirmBox, cancelBox;
RECT ButtonRect(const BYTE* record) {
    LONG bounds[4];
    memcpy(bounds, record + 18, sizeof(bounds));
    return {bounds[0], bounds[2], bounds[1] + 1, bounds[3] + 1};
}
bool Inside(const RECT& r, int x, int y) {
    return x >= r.left && x < r.right && y >= r.top && y < r.bottom;
}
Click Target(int x, int y) {
    if (x >= halfWidth) return {Button::Pick, (x == hoverX && y == hoverY) ? hoverId : noItem};
    if (Inside(socketBox, x, y)) return {Button::Place};
    if (Inside(confirmBox, x, y)) return {Button::Confirm};
    if (Inside(cancelBox, x, y)) return {Button::Cancel};
    return {};
}
void HandleMessage(MSG& msg) {
    const UINT m = msg.message;
    if (m == WM_LBUTTONDOWN) {
        panel.pressed = Target(**Var_D2CLIENT_MouseX(), **Var_D2CLIENT_MouseY());
    } else if (m == WM_LBUTTONUP) {
        const Click start = std::exchange(panel.pressed, Click{});
        const Click end = Target(**Var_D2CLIENT_MouseX(), **Var_D2CLIENT_MouseY());
        if (panel.next.button == Button::None) {
            if (start.button == end.button && start.id == end.id) panel.next = end;
            else if (start.button == Button::Pick && end.button == Button::Place)
                panel.next = {Button::Select, start.id};
        }
    } else if (m == WM_KEYUP && (msg.wParam == VK_ESCAPE || msg.wParam == VK_SPACE)) {
        panel.next = {Button::Cancel};
    }
    // Consume both halves of each gesture; vanilla inventory must not also
    // pick up, equip or drop the original behind the preview.
    if ((m >= WM_MOUSEFIRST && m <= WM_MOUSELAST && m != WM_MOUSEMOVE) ||
        (m >= WM_KEYFIRST && m <= WM_KEYLAST && m != WM_SYSKEYDOWN && m != WM_SYSKEYUP))
        msg.message = WM_NULL;
}
LRESULT CALLBACK FilterMessage(int code, WPARAM removed, LPARAM param) {
    if (code == HC_ACTION && removed == PM_REMOVE) {
        auto* msg = reinterpret_cast<MSG*>(param);
        std::lock_guard<std::mutex> lock(panelMutex);
        if (panel.active && msg->hwnd == window) HandleMessage(*msg);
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
    client = reinterpret_cast<BYTE*>(GetModuleHandleW(L"D2Client.dll"));
    if (!client || memcmp(client + 0x9F460, "\x81\xec\x60\x01\x00\x00\x56\xb9", 8) ||
        memcmp(client + 0x6E930, "\x83\xec\x48\x57\x33\xc0\xb9\x12", 8) ||
        memcmp(client + 0x6B5A0, "\x83\xec\x4c\x85\xdb\x55\x8b\x6c", 8) ||
        !*reinterpret_cast<void**>(client + 0x11BC10) ||
        *reinterpret_cast<void**>(client + 0x10B224) ||
        *reinterpret_cast<DWORD*>(client + 0x10B214) ||
        *reinterpret_cast<DWORD*>(client + 0xDECB0) != 2) return false;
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
// S14 +9FB00 measures an inventory cell at +6E930 and draws it via +6B5A0
// (EBX = unit, callee pops x/y). Do not run its cursor-mode mutation.
void DrawItem(UnitAny* item, int cx, int cy) {
    using Measure = void (__stdcall*)(UnitAny*, int, int, int*, int*);
    int w = 0, h = 0;
    reinterpret_cast<Measure>(client + 0x6E930)(item, 0, 0, &w, &h);
    if (!w || !h) return;
    const int left = cx - w / 2, top = cy - h / 2;
    const auto draw = client + 0x6B5A0;
    __asm {
        mov ebx, item
        push top
        push left
        call draw
    }
}

void DrawReceptacle(Button pressed) {
    auto& mode = *reinterpret_cast<DWORD*>(client + 0x10B210);
    const DWORD previous = mode;
    auto* buttons = client + 0xDEC60;
    const BYTE accept = buttons[38], cancel = buttons[78];
    mode = 0; // Horadric background, no NPC quest instructions.
    buttons[38] = pressed == Button::Confirm;
    buttons[78] = pressed == Button::Cancel;
    reinterpret_cast<void (__cdecl*)()>(client + 0x9F460)();
    buttons[38] = accept;
    buttons[78] = cancel;
    mode = previous;
}
} // namespace

// Server hooks publish only local, guarded identities; engine UI and packet
// APIs are called exclusively by the client. No cross-thread engine pointers.
void Open(DWORD player, DWORD altar, DWORD token) {
    std::lock_guard<std::mutex> lock(panelMutex);
    if (!token || (panel.active && panel.token == token)) return;
    panel = {};
    panel.active = true; panel.player = player; panel.altar = altar; panel.token = token;
    Note("Place an item in the Hellforge.");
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
            wchar_t message[] = L"Imbued! Your new rare item is beside the altar.";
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
    ServerSpawns::DrawBuffTimers(BH::path);
    if (!needsFrame.load(std::memory_order_acquire) || !presented) return;
    const int mx = **Var_D2CLIENT_MouseX(), my = **Var_D2CLIENT_MouseY();
    const auto* hovered = **Var_D2CLIENT_SelectedInvItem();
    const auto* buttons = client + 0xDEC60;
    Button pressed;
    DWORD placed, held;
    wchar_t message[256]{};
    {
        std::lock_guard<std::mutex> lock(panelMutex);
        if (!panel.active || panel.token != presented) return;
        panel.rendered = true;
        hoverX = mx; hoverY = my;
        halfWidth = static_cast<int>(**Var_D2CLIENT_ScreenSizeX()) / 2;
        hoverId = hovered && hovered->dwType == UNIT_ITEM ? hovered->dwUnitId : noItem;
        confirmBox = ButtonRect(buttons);
        cancelBox = ButtonRect(buttons + 40);
        pressed = panel.pressed.button;
        placed = panel.slot.id;
        held = pressed == Button::Pick ? panel.pressed.id : panel.held.id;
        MultiByteToWideChar(CP_UTF8, 0, panel.message, -1, message, _countof(message));
    }
    DrawReceptacle(pressed);
    UnitAny* player = D2CLIENT_GetPlayerUnit();
    const int cx = (socketBox.left + socketBox.right) / 2;
    if (auto* item = BackpackItem(player, placed))
        DrawItem(item, cx, (socketBox.top + socketBox.bottom) / 2);
    if (auto* item = BackpackItem(player, held)) DrawItem(item, mx, my);
    const DWORD font = D2WIN_SetTextSize(D2FONT_FONT8);
    DWORD pixels = 0, file = 0;
    D2WIN_GetTextWidthFileNo(message, &pixels, &file);
    D2WIN_DrawText(message, std::max<int>(6, cx - int(pixels) / 2), 64, Gold, 0);
    D2WIN_SetTextSize(font);
}
void __declspec(naked) DrawIntercept() {
    __asm {
        pushfd
        pushad
        call DrawClientDisplay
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
        if (action == "click") {
            Click hit;
            {
                std::lock_guard<std::mutex> lock(panelMutex);
                hit = Target(hoverX, hoverY);
            }
            if (hit.button != Button::None) ok = Activate(token, altar, hit);
        }
        if (action == "select" && field("item_id", item)) ok = Activate(token, altar, {Button::Select, item});
        if (action == "confirm") ok = Activate(token, altar, {Button::Confirm});
        if (action == "cancel") ok = Activate(token, altar, {Button::Cancel});
    }
    std::lock_guard<std::mutex> lock(panelMutex);
    return {{"ok", ok}, {"active", panel.active}, {"object_id", panel.altar}, {"visit_token", panel.token},
        {"has_item", panel.slot.id != noItem}, {"item_id", panel.slot.id == noItem ? 0u : panel.slot.id},
        {"input_ready", panel.active && panel.ready}, {"rendered", panel.rendered},
        {"held_id", panel.held.id == noItem ? 0u : panel.held.id},
        {"pending", panel.pending}, {"success", panel.success}, {"message", panel.message}};
}
} // namespace RoguelikeImbuePanel

nlohmann::json ServerSpawns::ImbuePanelAction(const nlohmann::json& args) {
    return RoguelikeImbuePanel::Probe(args);
}
