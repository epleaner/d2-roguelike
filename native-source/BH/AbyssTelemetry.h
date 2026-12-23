#pragma once
#include <array>
#include <atomic>
#include <cstdint>
#ifdef _WIN32
#include <Windows.h>
#include <cwchar>
#endif

// Standalone only. No strings, pointers, unit IDs, coordinates or game-owned
// objects cross the server callback boundary. The launcher replaces segment
// ordinals with random, retry-stable IDs before upload.
namespace AbyssTelemetry {
using Word = std::uint32_t;
enum Type : Word { Start, Resume, Offer, Restore, Reroll, Choose, Decline,
                   Clear, Death, Exit, BossDefeat, MarketBuy, Tome, EventReady };
struct Portal {
    Word depth{}, position{}, area{}, kind{}, reward{}, quality{}, monster{};
    Word mods[3]{};
};
struct Event {
    Word segment{}, sequence{}, playerClass{}, type{}, detail{};
    Portal portal{};
};
static_assert(sizeof(Event) == 15 * sizeof(Word));

template<class Zone>
Portal Describe(const Zone& zone, int index) noexcept {
    Portal p{};
    p.depth = zone.absoluteDepth > 0 ? zone.absoluteDepth : 1;
    p.position = index + 1;
    p.area = zone.level;
    p.kind = static_cast<Word>(zone.kind);
    p.reward = static_cast<Word>(zone.reward);
    p.quality = static_cast<Word>(zone.affixes.quality);
    if (p.kind <= 1 && zone.classId >= 0) p.monster = zone.classId + 1;
    for (unsigned i = 0; i < zone.affixes.count && i < 3; ++i)
        p.mods[i] = zone.affixes.modifiers[i].id + 1;
    return p;
}

// A single consumer drains the ring. Server callbacks never wait for either
// another producer or the writer. On overflow discard the rest of the segment
// rather than associate a selection with an incomplete offer set.
struct Recorder {
    std::array<Event, 256> ring{};
    std::atomic<Word> head{}, tail{};
    std::atomic_flag busy = ATOMIC_FLAG_INIT;
    std::atomic<bool> enabled{};
    void (*notify)() = nullptr;
    Word segment{}, sequence{}, playerClass{};
    Portal current{}, pending{};
    std::array<Portal, 3> options{};
    Type transition = Start;
    bool bossDefeated = false;

    template<class Callback>
    void Update(Callback callback) noexcept {
        if (!enabled.load(std::memory_order_acquire) || busy.test_and_set(std::memory_order_acquire)) return;
        callback(*this);
        busy.clear(std::memory_order_release);
    }
    void Push(Type type, Portal portal, Word detail = 0) noexcept {
        if (!current.area) return;
        const Word h = head.load(std::memory_order_relaxed);
        if (h - tail.load(std::memory_order_acquire) >= ring.size()) {
            current = {};
            return;
        }
        ring[h % ring.size()] = {segment, ++sequence, playerClass, type, detail, portal};
        head.store(h + 1, std::memory_order_release);
        if (notify) notify();
    }
    bool Pop(Event& event) noexcept {
        const Word t = tail.load(std::memory_order_relaxed);
        if (t == head.load(std::memory_order_acquire)) return false;
        event = ring[t % ring.size()];
        tail.store(t + 1, std::memory_order_release);
        return true;
    }
    void Stage(Type type, Word cls, Portal portal) noexcept {
        transition = type;
        playerClass = cls;
        pending = portal;
    }
    void Arrive(Word area) noexcept {
        if (!area || pending.area != area) return;
        if (transition != Choose) {
            ++segment;
            sequence = 0;
            current = pending;
        } else if (current.area) {
            current = pending;
        }
        Push(transition, pending);
        if (transition == Choose) {
            for (auto p : options)
                if (p.area && p.position != pending.position) Push(Decline, p);
        }
        pending = {};
        options = {};
        bossDefeated = false;
    }
    void Show(Type type, Portal p, Word effect = 0) noexcept {
        if (!p.position || p.position > options.size()) return;
        if (type == Reroll && effect == 2) options = {}; // Boss retires siblings.
        options[p.position - 1] = p;
        Push(type, p, effect);
    }
    void Outcome(Type type, Word detail = 0) noexcept {
        if (type == BossDefeat) {
            if (bossDefeated) return;
            bossDefeated = true;
        }
        Push(type, current, detail);
        if (type == Death || type == Exit) {
            current = {};
            pending = {};
        }
    }
};
inline Recorder recorder;
inline void Arrive(Word area) noexcept {
    recorder.Update([=](Recorder& r) { r.Arrive(area); });
}
inline void Outcome(Type type, Word detail = 0) noexcept {
    recorder.Update([=](Recorder& r) { r.Outcome(type, detail); });
}

#ifdef _WIN32
// Called once on the verified standalone bootstrap thread, never in DllMain.
inline HANDLE wake;
inline DWORD WINAPI Drain(void* raw) {
    HANDLE file = raw;
    Event event;
    unsigned remaining = 4096;
    while (remaining && WaitForSingleObject(wake, INFINITE) == WAIT_OBJECT_0) {
        while (remaining && recorder.Pop(event)) {
            DWORD written = 0;
            if (!WriteFile(file, &event, sizeof event, &written, nullptr) || written != sizeof event) {
                remaining = 0;
                break;
            }
            --remaining;
        }
    }
    recorder.enabled.store(false);
    CloseHandle(file);
    return 0;
}
inline void StartWriter() noexcept {
    wchar_t name[80]{}, root[MAX_PATH]{}, path[MAX_PATH]{};
    const DWORD size = GetEnvironmentVariableW(L"ABYSS_DECISIONS", name, 80);
    if (!size || size >= 80 || wcsspn(name, L"0123456789abcdefv.-") != size) return;
    const DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", root, MAX_PATH);
    if (!n || n >= MAX_PATH || root[1] != L':' || root[2] != L'\\' ||
        _snwprintf_s(path, MAX_PATH, _TRUNCATE, L"%s\\AbyssDecisions\\%s.bin", root, name) < 0) return;
    // Never recreate a spool after opt-out. The launcher creates an empty
    // file exclusively and can delete it while this handle is open.
    HANDLE file = CreateFileW(path, FILE_APPEND_DATA | FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_DELETE,
        nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (file == INVALID_HANDLE_VALUE) return;
    BY_HANDLE_FILE_INFORMATION info{};
    HMODULE pinned{};
    if (!GetFileInformationByHandle(file, &info) || info.nNumberOfLinks != 1 ||
        info.nFileSizeHigh || info.nFileSizeLow || (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) ||
        !GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
            reinterpret_cast<LPCWSTR>(&Drain), &pinned) || !(wake = CreateEventW(nullptr, FALSE, FALSE, nullptr))) {
        CloseHandle(file);
        return;
    }
    HANDLE worker = CreateThread(nullptr, 0, Drain, file, 0, nullptr);
    if (!worker) {
        CloseHandle(file);
        CloseHandle(wake);
        return;
    }
    CloseHandle(worker);
    recorder.notify = [] { SetEvent(wake); };
    recorder.enabled.store(true, std::memory_order_release);
}
#endif
} // namespace AbyssTelemetry
