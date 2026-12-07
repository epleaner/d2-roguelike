#pragma once

#include <array>

#include <cstdint>

namespace MerchantQuality {
constexpr std::uint32_t kBasisPoints = 10000;
constexpr std::uint32_t ItemTypeCode(char a, char b, char c, char d) {
    return static_cast<unsigned char>(a) |
        (std::uint32_t(static_cast<unsigned char>(b)) << 8) |
        (std::uint32_t(static_cast<unsigned char>(c)) << 16) |
        (std::uint32_t(static_cast<unsigned char>(d)) << 24);
}
// Direct class fields in the pinned S14 ItemTypes table, not inherited
// Equiv1/Equiv2 ancestry (e.g. knif has Equiv2=asm but is not class gear).
constexpr int ClassForType(std::uint32_t code) {
    switch (code) {
    case ItemTypeCode('a','b','o','w'):
    case ItemTypeCode('a','s','p','e'):
    case ItemTypeCode('a','j','a','v'): return 0;
    case ItemTypeCode('o','r','b','\0'):
    case ItemTypeCode('o','r','b',' '): return 1;
    case ItemTypeCode('h','e','a','d'): return 2;
    case ItemTypeCode('a','s','h','d'):
    case ItemTypeCode('2','h','c','s'): return 3;
    case ItemTypeCode('p','h','l','m'): return 4;
    case ItemTypeCode('p','e','l','t'): return 5;
    case ItemTypeCode('h','2','h','\0'):
    case ItemTypeCode('h','2','h','2'):
    case ItemTypeCode('h','2','h',' '):
    case ItemTypeCode('c','l','o','a'):
    case ItemTypeCode('a','s','m','\0'):
    case ItemTypeCode('a','s','m',' '): return 6;
    default: return -1;
    }
}
// Armor, weapons, magic and miscellaneous pages are source-pinned 0..3.
constexpr bool MayStockType(std::uint32_t code, int playerClass, bool akara) {
    const int itemClass = ClassForType(code);
    return itemClass < 0 || (akara && itemClass == playerClass);
}
constexpr unsigned StorePage(unsigned nativePage, int quality,
    bool ownedMarket, bool akara = false, bool matchingClass = false) {
    if (!ownedMarket || nativePage > 1) return nativePage;
    if (akara) return matchingClass ? 2u : nativePage;
    return quality >= 4 && quality <= 7 ? 2u : nativePage;
}
constexpr bool CandidateForPage(unsigned nativePage, unsigned targetPage,
    std::uint32_t typeCode, int playerClass, bool akara) {
    if (nativePage > 3 || targetPage > 3) return false;
    const int itemClass = ClassForType(typeCode);
    if (akara)
        return targetPage == 2 ? itemClass == playerClass :
            nativePage == targetPage && itemClass < 0;
    return itemClass < 0 &&
        (targetPage == 2 || targetPage == nativePage);
}
constexpr bool IsSkeletonKeyCode(std::uint32_t code) {
    return code == ItemTypeCode('k','e','y',' ') || code == ItemTypeCode('k','e','y','\0');
}
constexpr bool ForbiddenCode(std::uint32_t code) {
    if (IsSkeletonKeyCode(code)) return true;
    const std::uint32_t shortCode = code & 0x00ffffffu;
    // PD2's permanent dueling stock is not part of the Roguelike economy.
    switch (code) {
    case ItemTypeCode('p','v','p','p'):
    case ItemTypeCode('c','m','1','p'):
    case ItemTypeCode('c','m','2','p'):
    case ItemTypeCode('c','m','3','p'): return true;
    default: break;
    }
    if (shortCode == (ItemTypeCode('r','r','l','\0') & 0x00ffffffu) ||
        shortCode == (ItemTypeCode('r','p','r','\0') & 0x00ffffffu) ||
        shortCode == (ItemTypeCode('t','6','1','\0') & 0x00ffffffu) ||
        shortCode == (ItemTypeCode('t','6','2','\0') & 0x00ffffffu) ||
        shortCode == (ItemTypeCode('t','s','c','\0') & 0x00ffffffu) ||
        shortCode == (ItemTypeCode('i','s','c','\0') & 0x00ffffffu) ||
        shortCode == (ItemTypeCode('t','b','k','\0') & 0x00ffffffu) ||
        shortCode == (ItemTypeCode('i','b','k','\0') & 0x00ffffffu))
        return true;
    const char first = static_cast<char>(shortCode);
    const char second = static_cast<char>(shortCode >> 8);
    const char third = static_cast<char>(shortCode >> 16);
    if (first == 'r' && second == 'a' && third >= '1' && third <= '9')
        return true;
    if (first == 'r' && second == 'b' && third >= '1' && third <= '9')
        return true;
    if (first == 'r' && second == 'c' && third == '1')
        return true;
    return first == 'q' &&
        ((second == 'b' && third == 's') ||
         (second == 'm' && third == 't') ||
         (second == 's' && third == 'h') ||
         (second == 'c' && (third == 'h' || third == 'm')) ||
         (second == 'e' && third == 'q') ||
         (second == 's' && (third == 'o' || third == 'e')) ||
         (second == 'u' && third == 'n') ||
         (second == 'j' && third == 'w'));
}
enum class Merchant : std::uint8_t {
    Akara, Charsi, ClassSpecialist, Runeword, Craft, Gheed, Kashya
};
enum class NpcClass : int {
    Gheed = 147, Akara = 148, Kashya = 150, Charsi = 154,
    Alkor = 254, Larzuk = 511, Anya = 512
};
// Gheed and Kashya keep their native map-event and hireling identities.
constexpr int NpcClassForMerchant(Merchant merchant) {
    switch (merchant) {
    case Merchant::Akara: return static_cast<int>(NpcClass::Akara);
    case Merchant::Charsi: return static_cast<int>(NpcClass::Charsi);
    case Merchant::ClassSpecialist: return static_cast<int>(NpcClass::Anya);
    case Merchant::Runeword: return static_cast<int>(NpcClass::Larzuk);
    case Merchant::Craft: return static_cast<int>(NpcClass::Alkor);
    case Merchant::Gheed: return static_cast<int>(NpcClass::Gheed);
    case Merchant::Kashya: return static_cast<int>(NpcClass::Kashya);
    }
    return -1;
}
inline constexpr std::array<Merchant, 6> kRandomMerchantPool{{
    Merchant::Akara, Merchant::Charsi, Merchant::ClassSpecialist,
    Merchant::Runeword, Merchant::Craft, Merchant::Gheed
}};
inline constexpr std::array<int, 6> kRandomMerchantNpcClasses{{
    static_cast<int>(NpcClass::Akara), static_cast<int>(NpcClass::Charsi),
    static_cast<int>(NpcClass::Anya), static_cast<int>(NpcClass::Larzuk),
    static_cast<int>(NpcClass::Alkor), static_cast<int>(NpcClass::Gheed)
}};
constexpr bool IsRandomMerchantNpcClass(int classId) {
    for (int candidate : kRandomMerchantNpcClasses)
        if (candidate == classId) return true;
    return false;
}
constexpr bool RandomMerchantForNpcClass(int classId, Merchant& merchant) {
    for (std::size_t index = 0; index < kRandomMerchantNpcClasses.size(); ++index) {
        if (kRandomMerchantNpcClasses[index] != classId) continue;
        merchant = kRandomMerchantPool[index];
        return true;
    }
    return false;
}
template <typename Draw>
bool SelectRandomMerchantRoles(Draw draw,
    std::array<Merchant, 3>& selected) {
    auto pool = kRandomMerchantPool;
    std::array<Merchant, 3> result{};
    for (unsigned index = 0; index < result.size(); ++index) {
        const int chosen = draw(static_cast<int>(index),
            static_cast<int>(pool.size()));
        if (chosen < static_cast<int>(index) ||
            chosen >= static_cast<int>(pool.size()))
            return false;
        const auto swap = pool[index];
        pool[index] = pool[static_cast<unsigned>(chosen)];
        pool[static_cast<unsigned>(chosen)] = swap;
        result[index] = pool[index];
    }
    selected = result;
    return true;
}
constexpr int SocketableBaseQuality(bool normalPlaced, bool superiorPlaced,
    bool superiorAllowed, int randomQuality) {
    if (!normalPlaced) return 2;
    if (superiorAllowed && !superiorPlaced) return 3;
    return superiorAllowed && randomQuality == 3 ? 3 : 2;
}

inline constexpr std::array<int, 5> kMerchantClassesRequiringSelection{{
    static_cast<int>(NpcClass::Charsi), static_cast<int>(NpcClass::Kashya),
    static_cast<int>(NpcClass::Alkor), static_cast<int>(NpcClass::Larzuk),
    static_cast<int>(NpcClass::Anya)
}};

constexpr bool RandomMerchantPoolIsUnique() {
    for (std::size_t i = 0; i < kRandomMerchantPool.size(); ++i)
        for (std::size_t j = i + 1; j < kRandomMerchantPool.size(); ++j)
            if (kRandomMerchantPool[i] == kRandomMerchantPool[j]) return false;
    return true;
}
constexpr bool RandomMerchantNpcClassesAreUnique() {
    for (std::size_t i = 0; i < kRandomMerchantNpcClasses.size(); ++i)
        for (std::size_t j = i + 1; j < kRandomMerchantNpcClasses.size(); ++j)
            if (kRandomMerchantNpcClasses[i] == kRandomMerchantNpcClasses[j])
                return false;
    return true;
}
constexpr bool RandomMerchantNpcAssignmentsAreConsistent() {
    for (std::size_t i = 0; i < kRandomMerchantPool.size(); ++i)
        if (NpcClassForMerchant(kRandomMerchantPool[i]) !=
            kRandomMerchantNpcClasses[i])
            return false;
    return true;
}
constexpr bool RequiresMerchantSelection(int classId) {
    for (int candidate : kMerchantClassesRequiringSelection)
        if (candidate == classId) return true;
    return false;
}
static_assert(RandomMerchantPoolIsUnique(),
    "random merchant roles must not be duplicated");
static_assert(RandomMerchantNpcClassesAreUnique(),
    "random merchant roles must use distinct NPC classes");
static_assert(RandomMerchantNpcAssignmentsAreConsistent(),
    "role-to-NPC table must match the random merchant pool");

enum class Category : std::uint8_t {
    Supply, Wand, StaffScepter, NonthrowingDaggerClub, GeneralWeapon,
    Armor, ThrowingKnife, Quiver, ClassWeapon, ClassArmor, ClassOffhand,
    ClassSpecialWeapon, Jewelry, Jewel, Charm, Circlet,
    SocketableWeaponBase, SocketableArmorBase, Gem, Rune,
    CraftBlood, CraftCaster, CraftHitpower, CraftSafety, CraftVampiric,
    CraftBountiful, CraftPrismatic, Unique, Hireling, Unknown
};

enum ItemTypeTrait : std::uint32_t {
    TypeWeapon = 1u << 0, TypeArmor = 1u << 1,
    TypeWand = 1u << 2, TypeStaff = 1u << 3, TypeScepter = 1u << 4,
    TypeKnife = 1u << 5, TypeClub = 1u << 6, TypeThrowingKnife = 1u << 7,
    TypeBowQuiver = 1u << 8, TypeCrossbowQuiver = 1u << 9,
    TypeRing = 1u << 10, TypeAmulet = 1u << 11, TypeCharm = 1u << 12,
    TypeJewel = 1u << 13, TypeCirclet = 1u << 14, TypeGem = 1u << 15,
    TypeRune = 1u << 16, TypePotion = 1u << 17, TypeScroll = 1u << 18,
    TypeBook = 1u << 19, TypeKey = 1u << 20, TypeThrowablePotion = 1u << 21
};

// Build once per native ItemTypes row by following its Equiv1/Equiv2 codes
// into a caller-owned, cycle-checked ancestry buffer.
constexpr std::uint32_t TypeTraitsForCode(std::uint32_t code) {
    std::uint32_t traits = 0;
    if (code == ItemTypeCode('w','e','a','p')) traits |= TypeWeapon;
    if (code == ItemTypeCode('a','r','m','o')) traits |= TypeArmor;
    if (code == ItemTypeCode('w','a','n','d')) traits |= TypeWand;
    if (code == ItemTypeCode('s','t','a','f')) traits |= TypeStaff;
    if (code == ItemTypeCode('s','c','e','p')) traits |= TypeScepter;
    if (code == ItemTypeCode('k','n','i','f')) traits |= TypeKnife;
    if (code == ItemTypeCode('c','l','u','b')) traits |= TypeClub;
    if (code == ItemTypeCode('t','k','n','i')) traits |= TypeThrowingKnife;
    if (code == ItemTypeCode('b','o','w','q')) traits |= TypeBowQuiver;
    if (code == ItemTypeCode('x','b','o','q')) traits |= TypeCrossbowQuiver;
    if (code == ItemTypeCode('r','i','n','g')) traits |= TypeRing;
    if (code == ItemTypeCode('a','m','u','l')) traits |= TypeAmulet;
    if (code == ItemTypeCode('c','h','a','r')) traits |= TypeCharm;
    if (code == ItemTypeCode('j','e','w','l')) traits |= TypeJewel;
    if (code == ItemTypeCode('c','i','r','c')) traits |= TypeCirclet;
    if (code == ItemTypeCode('g','e','m','\0') ||
        code == ItemTypeCode('g','e','m',' ')) traits |= TypeGem;
    if (code == ItemTypeCode('r','u','n','e')) traits |= TypeRune;
    if (code == ItemTypeCode('p','o','t','i')) traits |= TypePotion;
    if (code == ItemTypeCode('s','c','r','o')) traits |= TypeScroll;
    if (code == ItemTypeCode('b','o','o','k')) traits |= TypeBook;
    if (code == ItemTypeCode('k','e','y','\0') ||
        code == ItemTypeCode('k','e','y',' ')) traits |= TypeKey;
    if (code == ItemTypeCode('t','p','o','t')) traits |= TypeThrowablePotion;
    return traits;
}

constexpr std::uint32_t TypeTraitsFromAncestry(
    const std::uint32_t* ancestry, std::size_t count) {
    if (ancestry == nullptr) return 0;
    std::uint32_t traits = 0;
    for (std::size_t i = 0; i < count; ++i)
        traits |= TypeTraitsForCode(ancestry[i]);
    return traits;
}

struct ItemTypeFacts {
    std::uint32_t traits;
    std::uint32_t directTypeCode;
    int itemClass;
    bool socketable;
};

constexpr bool IsClassGear(Category category) {
    return category == Category::ClassWeapon ||
        category == Category::ClassArmor ||
        category == Category::ClassOffhand ||
        category == Category::ClassSpecialWeapon;
}

constexpr bool IsCraftInfusion(Category category) {
    return category == Category::CraftBlood ||
        category == Category::CraftCaster ||
        category == Category::CraftHitpower ||
        category == Category::CraftSafety ||
        category == Category::CraftVampiric ||
        category == Category::CraftBountiful ||
        category == Category::CraftPrismatic;
}

constexpr std::uint32_t CraftInfusionCode(Category category) {
    switch (category) {
    case Category::CraftBlood: return ItemTypeCode('c','r','f','b');
    case Category::CraftCaster: return ItemTypeCode('c','r','f','c');
    case Category::CraftHitpower: return ItemTypeCode('c','r','f','h');
    case Category::CraftSafety: return ItemTypeCode('c','r','f','s');
    case Category::CraftVampiric: return ItemTypeCode('c','r','f','v');
    case Category::CraftBountiful: return ItemTypeCode('c','r','f','u');
    case Category::CraftPrismatic: return ItemTypeCode('c','r','f','p');
    default: return 0;
    }
}

constexpr Category CraftInfusionCategory(std::uint32_t code) {
    switch (code) {
    case ItemTypeCode('c','r','f','b'): return Category::CraftBlood;
    case ItemTypeCode('c','r','f','c'): return Category::CraftCaster;
    case ItemTypeCode('c','r','f','h'): return Category::CraftHitpower;
    case ItemTypeCode('c','r','f','s'): return Category::CraftSafety;
    case ItemTypeCode('c','r','f','v'): return Category::CraftVampiric;
    case ItemTypeCode('c','r','f','u'): return Category::CraftBountiful;
    case ItemTypeCode('c','r','f','p'): return Category::CraftPrismatic;
    default: return Category::Unknown;
    }
}

constexpr Category ClassGearCategory(std::uint32_t typeCode) {
    switch (typeCode) {
    case ItemTypeCode('a','b','o','w'):
    case ItemTypeCode('a','s','p','e'):
    case ItemTypeCode('a','j','a','v'): return Category::ClassWeapon;
    case ItemTypeCode('p','h','l','m'):
    case ItemTypeCode('p','e','l','t'):
    case ItemTypeCode('c','l','o','a'): return Category::ClassArmor;
    case ItemTypeCode('h','e','a','d'):
    case ItemTypeCode('a','s','h','d'): return Category::ClassOffhand;
    case ItemTypeCode('o','r','b','\0'):
    case ItemTypeCode('o','r','b',' '):
    case ItemTypeCode('h','2','h','\0'):
    case ItemTypeCode('h','2','h','2'):
    case ItemTypeCode('h','2','h',' '):
    case ItemTypeCode('2','h','c','s'): return Category::ClassSpecialWeapon;
    default: return Category::Unknown;
    }
}

constexpr Category ClassifyItem(Merchant merchant, const ItemTypeFacts& type,
    int quality, std::uint32_t itemCode) {
    const Category infusion = CraftInfusionCategory(itemCode);
    if (infusion != Category::Unknown) return infusion;
    if (ForbiddenCode(itemCode) ||
        (type.traits & TypeThrowablePotion) != 0)
        return Category::Unknown;
    if (merchant == Merchant::Gheed)
        return quality == 7 ? Category::Unique : Category::Unknown;
    if (merchant == Merchant::Kashya) return Category::Unknown;
    if (merchant == Merchant::Runeword && type.socketable) {
        if ((type.traits & TypeWeapon) != 0)
            return Category::SocketableWeaponBase;
        if ((type.traits & TypeArmor) != 0)
            return Category::SocketableArmorBase;
    }
    if (type.itemClass >= 0)
        return ClassGearCategory(type.directTypeCode);
    if ((type.traits & TypeCirclet) != 0) return Category::Circlet;
    if ((type.traits & TypeThrowingKnife) != 0)
        return Category::ThrowingKnife;
    if ((type.traits & (TypeBowQuiver | TypeCrossbowQuiver)) != 0)
        return Category::Quiver;
    if ((type.traits & (TypeRing | TypeAmulet)) != 0)
        return Category::Jewelry;
    if ((type.traits & TypeJewel) != 0) return Category::Jewel;
    if ((type.traits & TypeCharm) != 0) return Category::Charm;
    if ((type.traits & TypeGem) != 0) return Category::Gem;
    if ((type.traits & TypeRune) != 0) return Category::Rune;
    if ((type.traits & (TypePotion | TypeScroll | TypeBook | TypeKey)) != 0)
        return Category::Supply;
    if ((type.traits & TypeWeapon) != 0) {
        if ((type.traits & TypeWand) != 0) return Category::Wand;
        if ((type.traits & (TypeStaff | TypeScepter)) != 0)
            return Category::StaffScepter;
        if ((type.traits & (TypeKnife | TypeClub)) != 0)
            return Category::NonthrowingDaggerClub;
        return Category::GeneralWeapon;
    }
    if ((type.traits & TypeArmor) != 0) return Category::Armor;
    return Category::Unknown;
}

constexpr bool IsEquipment(Category category) {
    return category == Category::Wand ||
        category == Category::StaffScepter ||
        category == Category::NonthrowingDaggerClub ||
        category == Category::GeneralWeapon || category == Category::Armor ||
        category == Category::ThrowingKnife || category == Category::Quiver ||
        IsClassGear(category) || category == Category::Jewelry ||
        category == Category::Jewel || category == Category::Charm ||
        category == Category::Circlet;
}

// Vendor gear is magic unless the compiled base permits rare quality.
// Keep this separate from AtLevel(): monster loot has its own five-tier odds.
constexpr unsigned ShopRarePercent(int playerLevel) {
    const int level = playerLevel < 1 ? 1 : playerLevel > 99 ? 99 : playerLevel;
    return 5u + 75u * static_cast<unsigned>(level - 1) / 98u;
}

constexpr bool IsSocketableBase(Category category) {
    return category == Category::SocketableWeaponBase ||
        category == Category::SocketableArmorBase;
}

constexpr bool AllowsQuality(Category category, int quality) {
    if (IsSocketableBase(category)) return quality == 2 || quality == 3;
    if (category == Category::Unique) return quality == 7;
    if (category == Category::Unknown) return false;
    return !IsEquipment(category) || (quality >= 4 && quality <= 7);
}

constexpr int CraftStoreTab(Category category) {
    if (IsCraftInfusion(category)) return 0;
    switch (category) {
    case Category::Wand:
    case Category::StaffScepter:
    case Category::NonthrowingDaggerClub:
    case Category::GeneralWeapon:
    case Category::ThrowingKnife:
    case Category::ClassWeapon:
    case Category::ClassSpecialWeapon: return 1;
    case Category::Armor:
    case Category::ClassArmor:
    case Category::ClassOffhand:
    case Category::Circlet: return 2;
    case Category::Jewelry: return 3;
    default: return -1;
    }
}

constexpr bool CandidateForMerchant(Merchant merchant, Category category,
    int itemClass, int playerClass) {
    switch (merchant) {
    case Merchant::Akara:
        return category == Category::Supply || category == Category::Wand ||
            category == Category::StaffScepter ||
            category == Category::NonthrowingDaggerClub;
    case Merchant::Charsi:
        return category == Category::GeneralWeapon ||
            category == Category::Armor || category == Category::ThrowingKnife ||
            category == Category::Quiver;
    case Merchant::ClassSpecialist:
        return (IsClassGear(category) && itemClass >= 0 &&
            itemClass == playerClass) ||
            category == Category::Jewelry ||
            category == Category::Charm || category == Category::Circlet;
    case Merchant::Runeword:
        return IsSocketableBase(category) || category == Category::Gem ||
            category == Category::Rune || category == Category::Jewel;
    case Merchant::Craft:
        return CraftStoreTab(category) >= 0 &&
            (!IsClassGear(category) || (itemClass >= 0 && itemClass == playerClass));
    case Merchant::Gheed:
        return category == Category::Unique;
    case Merchant::Kashya:
        return category == Category::Hireling;
    }
    return false;
}

constexpr int StoreTab(Merchant merchant, Category category) {
    switch (merchant) {
    case Merchant::Akara:
        if (category == Category::Wand) return 0;
        if (category == Category::StaffScepter) return 1;
        if (category == Category::NonthrowingDaggerClub) return 2;
        if (category == Category::Supply) return 3;
        break;
    case Merchant::Charsi:
        if (category == Category::Armor) return 0;
        if (category == Category::GeneralWeapon) return 1;
        if (category == Category::ThrowingKnife) return 2;
        if (category == Category::Quiver) return 3;
        break;
    case Merchant::ClassSpecialist:
        if (category == Category::Jewelry) return 0;
        if (category == Category::Charm) return 1;
        if (category == Category::Circlet) return 2;
        if (IsClassGear(category)) return 3;
        break;
    case Merchant::Runeword:
        if (category == Category::SocketableWeaponBase) return 0;
        if (category == Category::SocketableArmorBase) return 1;
        if (category == Category::Gem || category == Category::Jewel) return 2;
        if (category == Category::Rune) return 3;
        break;
    case Merchant::Craft:
        return CraftStoreTab(category);
    case Merchant::Gheed:
        if (category == Category::Unique) return 0;
        break;
    case Merchant::Kashya:
        if (category == Category::Hireling) return 0;
        break;
    }
    return -1;
}

constexpr bool MayStockItem(Merchant merchant, Category category,
    int itemClass, int playerClass, int quality, std::uint32_t itemCode) {
    if (!CandidateForMerchant(merchant, category, itemClass, playerClass) ||
        StoreTab(merchant, category) < 0 || ForbiddenCode(itemCode) ||
        !AllowsQuality(category, quality))
        return false;
    if (merchant == Merchant::Craft && IsEquipment(category) &&
        quality != 4 && quality != 6)
        return false;
    const Category itemInfusionCategory = CraftInfusionCategory(itemCode);
    if (itemInfusionCategory != Category::Unknown &&
        itemInfusionCategory != category)
        return false;
    return !IsCraftInfusion(category) ||
        CraftInfusionCode(category) == itemCode;
}


enum class Tier : std::uint8_t { White, Magic, Rare, Unique, Set };


struct Distribution {
    std::uint16_t white;
    std::uint16_t magic;
    std::uint16_t rare;
    std::uint16_t unique;
    std::uint16_t set;
};

constexpr Distribution AtLevel(int characterLevel) {
    const unsigned level = characterLevel < 1 ? 1u :
        characterLevel > 99 ? 99u : static_cast<unsigned>(characterLevel);
    const unsigned progress = level - 1;
    const unsigned white = 8200 - 8200 * progress / 98;
    const unsigned rare = 100 + 4900 * progress / 98;
    const unsigned specialProgress = level <= 25 ? 0 : level - 25;
    const unsigned special = 3000 * specialProgress * specialProgress *
        (222 - 2 * specialProgress) / (74 * 74 * 74);
    const unsigned unique = special / 2;
    const unsigned set = special - unique;
    const unsigned magic = kBasisPoints - white - rare - special;
    return {static_cast<std::uint16_t>(white),
        static_cast<std::uint16_t>(magic), static_cast<std::uint16_t>(rare),
        static_cast<std::uint16_t>(unique), static_cast<std::uint16_t>(set)};
}

constexpr Tier Select(int characterLevel, std::uint32_t roll) {
    const Distribution odds = AtLevel(characterLevel);
    const unsigned sample = roll < kBasisPoints ? roll : kBasisPoints - 1;
    if (sample < odds.white) return Tier::White;
    if (sample < odds.white + odds.magic) return Tier::Magic;
    if (sample < odds.white + odds.magic + odds.rare) return Tier::Rare;
    if (sample < odds.white + odds.magic + odds.rare + odds.unique)
        return Tier::Unique;
    return Tier::Set;
}

constexpr int ToItemQuality(Tier tier, int nativeQuality) {
    switch (tier) {
    case Tier::White: return nativeQuality == 3 ? 3 : 2;
    case Tier::Magic: return 4;
    case Tier::Rare: return 6;
    case Tier::Unique: return 7;
    case Tier::Set: return 5;
    }
    return nativeQuality;
}
} // namespace MerchantQuality
