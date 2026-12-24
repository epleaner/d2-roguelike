#pragma once

#include "RoguelikeUber.h"
#include <cstdint>
#include <cstring>

namespace RoguelikeUber {
struct Ticket {
    char code[5];
    int classId;
    int level;
};

inline constexpr Ticket tickets[] = {
    {"pk1 ", 707, 133}, {"pk2 ", 706, 135}, {"pk3 ", 708, 134},
    {"uml1", 707, 133}, {"uml2", 706, 135}, {"uml3", 708, 134},
    {"usk1", 707, 133}, {"usk2", 706, 135}, {"usk3", 708, 134},
    {"uba ", 989, 168}, {"ubtm", 704, 185}, {"dcma", 789, 137},
    {"luca", 1112, 188}, {"rtma", 933, 163},
};

constexpr bool Destination(int level, int classId) noexcept {
    for (const auto& ticket : tickets)
        if (ticket.level == level && ticket.classId == classId) return true;
    return false;
}

inline const Ticket* TicketForCode(const char code[4]) noexcept {
    for (const auto& ticket : tickets) {
        if (!std::memcmp(ticket.code, code, 3) && (ticket.code[3] == code[3] ||
                (ticket.code[3] == ' ' && !code[3]))) return &ticket;
    }
    return nullptr;
}

// Stock cube rows cycle uber-difficulty (stat 185) on the same item ID.
constexpr bool ValidTier(int classId, int tier) noexcept {
    switch (Classify(classId)) {
    case Encounter::DiabloClone:
    case Encounter::Lucion:
    case Encounter::Rathma: return tier >= 0 && tier <= 2;
    case Encounter::None: return false;
    default: return tier == 0;
    }
}

struct Reservation {
    const Ticket* ticket = nullptr;
    int tier = 0;
    std::uint64_t serial = 0;

    bool Matches(const Ticket* current, int currentTier, std::uint64_t currentSerial) const noexcept {
        return ticket && ticket == current && serial && serial == currentSerial &&
            tier == currentTier && ValidTier(ticket->classId, tier);
    }
};
} // namespace RoguelikeUber
