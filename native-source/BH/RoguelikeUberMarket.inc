// Included in ServerSpawns alongside the other Market quote state. Only the
// packed vendor class / stock GUID crosses from the game to the UI thread.
namespace UberMarket {
constexpr std::uint32_t Code(const char (&text)[5]) {
    return MerchantQuality::ItemTypeCode(text[0], text[1], text[2], text[3]);
}
struct Ingredient {
    std::uint32_t code;
    unsigned price;
};
constexpr Ingredient pool[] = {
    {Code("pk1 "), 3000000}, {Code("pk2 "), 3000000}, {Code("pk3 "), 3000000},
    {Code("ubaa"), 3000000}, {Code("ubab"), 3000000}, {Code("ubac"), 3000000},
    {Code("dcbl"), 4000000}, {Code("dcso"), 4000000},
    {Code("lucb"), 4000000}, {Code("lucc"), 4000000}, {Code("lucd"), 4000000},
    {Code("rtmv"), 5000000}, {Code("rtmo"), 5000000}, {Code("cm2f"), 5000000},
};
constexpr unsigned Price(std::uint32_t code) {
    for (const auto& ingredient : pool)
        if (ingredient.code == code) return ingredient.price;
    return 0;
}
// A reload rebinds the NPC and stock GUIDs but does not change the draw.
// Neither owned items nor the native stock refresh seed enter this roll.
inline std::uint32_t Choice(std::string_view character, int area, int absoluteDepth) {
    if (absoluteDepth < 60) return 0;
    auto random = RoguelikeEssences::Random(character, area, absoluteDepth, 0x55424552);
    return pool[random() % (sizeof(pool) / sizeof(pool[0]))].code;
}
struct Offer {
    std::uint32_t npcId = 0;
    std::uint32_t code = 0;
    bool sold = false;
};
std::atomic<std::uint64_t> quote{0};
thread_local std::uint32_t constructing = 0;

inline void Clear() {
    quote.store(0, std::memory_order_release);
}
inline bool Matches(std::uint32_t vendor, std::uint32_t item) {
    return item && quote.load(std::memory_order_acquire) == RoguelikeEssences::QuoteId(vendor, item);
}
inline void Commit(Offer& offer, std::uint32_t item) {
    if (!item || static_cast<std::uint32_t>(quote.load(std::memory_order_acquire)) != item) return;
    offer.sold = true;
    Clear();
}
// Called only on a fresh native inventory fill. BF810 resets the inventory
// first. Republish the same unsold offer there, not on every trade open.
template<class Place>
bool Stock(const Offer& offer, std::uint32_t npcId, std::uint32_t vendor, Place place) {
    if (offer.sold || !offer.code || offer.npcId != npcId) return true;
    Clear();
    constructing = offer.code;
    const std::uint32_t item = place(offer.code);
    constructing = 0;
    if (!item) return false;
    quote.store(RoguelikeEssences::QuoteId(vendor, item), std::memory_order_release);
    return true;
}
} // namespace UberMarket
