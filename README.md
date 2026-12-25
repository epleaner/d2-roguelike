# The Abyss

A single-player roguelike for Project Diablo 2. Each map ends with a choice of portals. Your route determines what loot you can find.

[Install](#install) · [The run](#the-run) · [Tome upgrades](#tome-upgrades) · [Portal rerolls](#roguelike-items) · [Loot filters](#loot-filters) · [Troubleshooting](#updates-and-troubleshooting)

| [Hunt for uniques](#where-to-find-loot) | [Farm runes](#modifiers) |
| --- | --- |
| [![Rare portal: monsters deal 21% more physical damage, with a bonus to unique drops](https://abyss.elipleaner.com/gallery/zones/unique-rare.webp)](https://abyss.elipleaner.com/gallery/zones/unique-rare.webp) | [![Socket bases, gems, runes and jewels portal](https://abyss.elipleaner.com/gallery/zones/socketables-magic.webp)](https://abyss.elipleaner.com/gallery/zones/socketables-magic.webp) |
| **[Choose a Tome upgrade](#tome-upgrades)** | **[Use the Hellforge](#optional-encounters)** |
| [![Increased Attack Speed inscription on the Ancients’ Summit](https://abyss.elipleaner.com/gallery/encounters/summit.webp)](https://abyss.elipleaner.com/gallery/encounters/summit.webp) | [![A sword in the Hellforge before its modifiers are replaced](https://abyss.elipleaner.com/gallery/encounters/imbue-offering.webp)](https://abyss.elipleaner.com/gallery/encounters/imbue-offering.webp) |

[More screenshots](https://abyss.elipleaner.com/gallery/) · [Join the Discord](https://discord.gg/esbR8chxTN) for release announcements, bug reports, and feature requests.

## Install

Requires Windows and [Project Diablo 2](https://www.projectdiablo2.com/download) Season 14 Patch #2.

**Single Player only.** Connecting to PD2 Online with the mod installed puts your account at risk.

[Download The-Abyss.exe](https://github.com/epleaner/pd2-abyss/releases/latest/download/The-Abyss.exe)

1. Close the game and copy the entire Diablo II folder, including `ProjectD2`.
2. Put the launcher in the copy, next to `ProjectD2`.
3. Run the launcher, select the copy and click **Play**. The first install requires internet access.

To update, close the game and click **Update launcher**. After it restarts, select the same copy and click **Play** while online. Updates leave your saves and run progress intact. [Release notes](https://github.com/epleaner/pd2-abyss/releases/latest)

Check **Fullscreen** beside **Play**, or uncheck it for windowed mode. Each installation remembers its own setting. **Play in Wine** still uses a maximized window.

**Anonymous telemetry** is on by default. Uncheck it before you play to turn off recording and delete pending uploads. Keep the launcher open until you exit the game so it can send your class, depth, portal choices, purchases and outcomes to help balance the game. It uses a random ID for each run segment, not your character name or save.

Using a launcher older than v0.8.76? Replace it once with the download above. The launcher now checks for updates when it opens. Click **Update launcher** when offered to install the new version and restart the launcher.

**Installed mod** shows the version in the selected folder. If a newer version is available, you’ll see it next to **Update mod**. Click it to update without starting the game. The launcher version appears in the title bar.

[Set up a loot filter](#loot-filters)

Windows may warn you because the launcher has no Windows publisher certificate. The launcher verifies signed mod and launcher updates. [Checksums](https://github.com/epleaner/pd2-abyss/releases/latest/download/SHA256SUMS) · [Defender scan](https://github.com/epleaner/pd2-abyss/releases/latest/download/defender-scan.json)

Using Lutris or Wine? Choose **Play in Wine**. Read the [Wine setup notes](#wine-setup-notes) before enabling Windows 7 mode. Linux support is experimental.

Seeing “Required authenticated map archive differs”? Replace the old launcher with the download above, select the same copy and click **Play**. The new launcher checks the files inside map archives instead of requiring an exact archive size.

### Wine setup notes

Run the launcher in the same 64-bit Wine prefix as PD2, with 32-bit game support. Use a short ASCII path such as `C:\Games\Abyss`. Close the game in every prefix first: the launcher cannot see processes in another prefix.

Choose **Play in Wine** to start with sound enabled. The window maximizes after the intro. If prompted, confirm Windows 7 mode. This setting applies to every `Game.exe` in that prefix, not to the launcher or the entire prefix. To undo it, open **winecfg → Applications**, select `Game.exe` and restore the previous Windows version. Regular **Play** keeps the standard graphics and sound options but does not reset Wine settings.

## The run

Kill the first Zombie and pick up the **Tome of Rememberance**, **Horadric Cube** and **Horadric Almanac**. Keep the Tome in your charm inventory.

Clear a combat map to earn a level on top of your kill XP. Your living mercenary also gains a level, up to your level and level 99. Chat shows how many monsters are left, including any you haven’t seen yet.

After the last monster dies, look near your character for up to three red portals. If you’re in a tight corner and the exits haven’t opened, step onto open floor. The game retries nearby rather than placing portals in a distant room. This also applies to events and saved choices.

[Monster portals](https://abyss.elipleaner.com/gallery/#zones) show the reward, map size, modifiers and any change in monster density. Boss portals show just the boss’s name. When one appears, it’s the only way forward.

The automap shows living enemies as small red dots by default. To hide them, set **Esc → Options → Automap Options → Show Monsters** to **No**. The game remembers your choice.

Treasure, Sanctuary, Evil Urns and Armory portals lead to a random small map. You can leave through any of the three exits without using the objects.

**Pick up your loot before you leave.** Portals are one-way. Even if you see the same map again, your old drops will be gone.

### Save and resume

Use **Save and Exit**. Load the same character in Single Player and choose **Return to the Abyss** in town. You’ll return to the same depth with the same portal choices, including any rerolls. Cleared fights stay empty. Pick up your drops before leaving.

If you leave after a kill but before the clear, the fight restarts. The rebuilt pack gives no kill XP or drops. Finish the fight to open the exits.

### Death and item restrictions

Death ends the run even on Softcore. You lose everything you picked up. Your stats and skills reset, and you start again in town at level 1 with your class’s starting gear.

Town Portal and Identify scrolls and tomes aren’t available. Monsters have an extra chance to drop Minor Mana Potions through depth 10, highest at depth 1.

### Depth and difficulty

- **Depth 5:** Your first Tome upgrade, if you’re carrying the Tome. Optional encounters can start appearing here.
- **Through depth 15:** Monsters don’t passively regenerate life. Through depth 50, map modifiers that grant monsters life leech, regeneration or flat physical damage reduction give you a reward bonus instead.
- **Bosses:** Both your level and depth must qualify. Act bosses need at least 12 for Andariel, 22 for Duriel, 26 for Mephisto, 40 for Diablo and 60 for Baal. Higher monster level requirements still apply.
- **Depths 31–80:** You lose 2 points of elemental and poison resistance per depth, for a total of −100. The All Resistances inscription offsets part of the penalty.
- **Depths 61–180:** Monsters’ minimum base physical resistance reaches 20% at 80, 40% at 100 and 60% at 120, then rises one point every four floors to 75% at 180. Higher resistances and existing immunities stay in place. The increase alone won’t create a new immunity or cancel curses.
- **Depths 31–99:** Each floor adds 1 percentage point of monster life and half a point of physical attack damage. Weak attacks also gain a rising minimum. Regular monsters use the same attack rating and defense scaling as scripted enemies.
- **Every enemy scales with depth.** Bosses, Nemeses, evil mercenaries, summoned enemies and optional fights follow the same rules as regular monsters. Your mercenary and summons don’t get enemy bonuses.
- **Past 99:** Compared with depth 99, enemies deal 2× damage at 120, 4.86× at 199 and 10× at 500, including spells and damage over time. At 199, the life multiplier is 3.84× higher than at 99. Magic, elemental and poison resistances below 75% rise toward 75%. A monster starting at 0% reaches 50% at 199.
- **Rewards scale, except gold.** At 199, eligible focused drop chances and high rune weights double before caps. Racks and imbues favor stronger affixes. Gold drops and Gold Find get no extra depth bonus after 99. Treasure gold stays at 500,000–750,000 per pile from 99 onward. Fixed trophies and no-drop rules stay the same.
- **Deep portals:** At 199, 96% of new monster portals roll rare and eligible numerical modifiers double before caps. Higher risk improves rewards. Saved choices keep their rolls.
- **Depth 40:** Monster maps gain an Extra Strong pack. From depth 60, it includes a champion.
- **Depth 51:** A PD2 Invader of your class can hunt you on monster maps. The chance grows every floor: 10% at 60, 55% at 80 and 100% at 100. Starting at 100, a second Nemesis can be any of the seven classes. Its chance starts at 0.25% and rises by 0.25 percentage points per floor, up to 10%.
  Look for **Twin** in dark gray after the monster name. Gold names warn you which mercenaries will attack: **Rogues**, **Desert Guards**, **Iron Wolves**, **Ascendants** or **Barbarians**. Two companies can share a squad and attack alongside Twins. The squad still has at most ten mercenaries.
  Each mercenary rolls a PD2 hireling specialty. Rogues fire elemental or magic arrows from range. Two Desert Guards can bring different auras, such as Thorns and Defiance. Waheed the Traitor is a separate boss.
  Both Corrupted Heroes wear a full set of class-specific gear. They start in magic Exceptional gear and switch to Elite rares at depth 70.
- **Depth 60:** Boss portals can pit you against two act bosses at once. Most fights are still singles.
- **Depth 80:** You can also face three act bosses at once. Pairs and trios can mix Andariel, Duriel, Mephisto, Diablo and Baal in any combination, including repeats. The portal lists every boss. They start spread out where the arena allows. Defeat them all for one payout. Map bosses and hostile mercenaries unlock at 80, followed by Ubers at 85.
  Ordinary monster portals now have a 10% chance to add a hostile mercenary squad. It starts with one mercenary and grows by one every ten floors, up to ten at depth 170. Each mercenary’s stats, skills and gear scale with depth, not squad size.
  Mercenaries start with six magic Elite pieces and switch to rares at 90.
  Both mercenaries and Corrupted Heroes get stronger rare rolls and reach six affixes at 105. They get unique weapons at 110, helms, armor and shields where applicable at 115, and gloves, boots and belts at 120. Expect runeword armor at 125 and runeword weapons at 130.

Monster zones have at least four enemies at depth 100. The minimum rises by one every 25 depths, up to nine at depth 225.

### Where to find loot

| Portal | Drops |
| --- | --- |
| Equipment | Normal, magic and rare gear. Base rare chance rises from 38% to 60% by depth 46. |
| Socket bases, gems, runes and jewels | Bases with open sockets, gems, runes and jewels. Gems are regular through depth 14. Flawless starts at 15, and all gems here are Perfect from 35. |
| Unique or Set | Only items of the listed quality. Set portals give missing pieces of a started set double weight and won't repeat a piece until every currently eligible piece of that set has dropped this run. |
| Jewelry | Rings and amulets |
| Charm | Charms |

Unique, Set, Jewelry and Charm zones can drop nothing, even on a full clear. The starting monster count sets the odds for the whole map. Your class doesn’t affect drops. Item level and rarity still matter, so exceptional and elite uniques are harder to find.

Socketables and Treasure Fallen favor higher runes. Bases can roll up to three sockets early and more after item level 25, subject to the base’s limit.

[Game tables](https://abyss.elipleaner.com/tables) list the odds by depth and monster count. Check whether a roll is per kill, per clear or per chest slot. For an offline copy, download `abyss-tables.json` from the [latest release](https://github.com/epleaner/pd2-abyss/releases/latest).

### Modifiers

- **Fortune** gives more rares in Equipment, an extra rune roll per ordinary kill in Socketables, and better drop odds on kills and clears in specialty zones. An Edict changes the bonus to match the new reward.
- **Magic Find** improves specialty drops, rare Equipment rolls, accessory quality and the chance of a unique boss reward. It has diminishing returns. On Socketables maps, the portal’s Magic Find bonus improves rune odds instead.
- **Monster XP** affects kills only. At character level 99, the portal bonus improves rewards instead.
- **Elevated** raises area level up to 99.

Some rings, amulets and boots grant 1% Magic Find or monster XP per zone entered, up to 99% per affix. Equipped bonuses stack.

### Markets, shrines and treasure

**Market:** Any of the five act towns can appear. Talk to a merchant to heal. Each new Market has three merchants with fresh stock, plus Kashya. She offers all 13 mercenary types for 50,000 gold each. A new hire replaces your current mercenary.

| Merchant | Stock |
| --- | --- |
| Akara | Wands, staves, scepters, daggers, clubs and supplies |
| Anya | Jewelry, charms, circlets and gear for your class |
| Larzuk | Socketable bases, runes, gems and jewels |
| Alkor | Craft Infusions and bases for crafting |
| Gheed | Five unidentified items, 1,000,000 gold each. Every purchase rolls a unique in the chosen base family. |

Market stock follows run depth, not character level. Stock item level is depth plus five, capped at 99. Eligible gear goes from 5% rare at depth 1 to 80% at 99.

Gheed rolls the base tier when you buy. Normal is always possible. Exceptional unlocks at depth 35 and Elite at 65. Reopening his shop won’t refresh the choices.

Anya and Alkor display rings on the left and amulets on the right. Markets have no stash or waypoint.

Every Market vendor pays up to the same amount per item. The limit rises from 5,000 gold at depth 1 to 25,000 at 40 and 35,000 at 80.

**Sanctuary:** Five shrines surround a well: experience, stamina, skill and two random shrines. Shrine buffs keep their remaining time when you take a portal. The chest holds 4–10 rejuvenations, all full from character level 65.

**Treasure:** Each of the five chests drops 1–3 pieces of gear and 1–3 piles of gold, with a separate chance at an Edict. The first chest you open also drops 1–2 Worldstone Shards, up to 3 at higher depths. Chests don’t drop runes. Try Socketables or Treasure Fallen instead.

**Respec:** Combine one essence from each row in the Horadric Cube to make a Token of Absolution. The final act boss has a 15% chance to drop its essence through depth 99 and 30% at 199. From depth 12, 10% of Markets offer one essence for **1,000,000 gold**, favoring a type you’re missing.

| Boss | Essence |
| --- | --- |
| Andariel or Duriel | Twisted Essence of Suffering |
| Mephisto | Charged Essence of Hatred |
| Diablo | Burning Essence of Terror |
| Baal | Festering Essence of Destruction |

### Optional encounters

These portals can appear from depth 5. You can leave any of them right away.

Armory, Evil Urns, Treasure Fallen, Treasure and Sanctuary use only Small areas: Courtyard and Djinn. Five chests, urns or shrines form a circle on open ground.

| Encounter | How to get the reward |
| --- | --- |
| Armory | Three weapon racks and three armor stands each drop two identified rares. Each rack has a 75% chance to favor an eligible class-specific base on the first drop. Neither item can be locked to another class. Each affix rolls the best value in its tier. From depth 50, bases are exceptional or elite. At 70 each item gets six affixes, at 90 only elite bases drop, at 110 at least two affixes are top tier, and at 130 every item is corrupted. |
| Evil Urns | Each of the five urns releases six champions or a unique with five minions, with equal odds. Gear and potion tiers scale with depth. Kill the whole pack for a Craft Infusion. You can open several urns at once. |
| Horadric Malus | Kill The Smith in the Barracks, then click his stand for 3–5 Puzzlepieces. Each can become a Puzzlebox: 0% at depth 5, 50% at 52 and 100% from 99. By depth 199 you get five boxes. |
| Treasure Fallen | Chase two or three runners past the towers. Each drops one item at half life and three on death. A one-shot drops all four. Look for runes, jewels, Puzzlepieces, Demonic Cubes and Craft Infusions. |
| Hellforge | Use the forge beside the pillars in the Pandemonium Fortress to turn one item into a rare with a random corruption. |

**Imbuing replaces every modifier**, including unique, set, crafted and corruption bonuses. The item keeps its base, ethereal status and original item level. The new affixes roll like Armory rares. You can’t imbue runewords, quest items or items with filled sockets.

Place the item in the altar slot and click the check mark. Pick up the result **on the ground beside the altar**. Canceling keeps both the item and your chance to imbue.

### Uber encounters

Uber ingredients start dropping at depth 60. There’s no additional level requirement. Ubers don’t appear at random.

**Keys work directly.** Right-click a Key of Terror, Hate or Destruction, then click an open portal. No Cube required. One key is spent when the portal changes. Keys and tickets from older saves still work.

For the other five encounters, cube the three listed ingredients and use the result like a key. Vision of Terror, Shadow of Hatred and Voidstone can be cubed alone to cycle difficulty. [Recipes and sources](https://abyss.elipleaner.com/docs/#uber-encounters) · [Item tooltips](https://abyss.elipleaner.com/gallery/#ingredients)

| Encounter | Key or ingredients |
| --- | --- |
| Lilith | Key of Terror from an Evil Urns clear |
| Uber Izual | Key of Hate from a Treasure Fallen clear |
| Uber Duriel | Key of Destruction from the Smith |
| Uber Tristram | Diablo’s Horn, Mephisto’s Brain and Baal’s Eye from the three mini-Ubers |
| Uber Ancients | Three different sigils: one from Socketables or Charms, one from Equipment or Unique, one from Set or Jewelry |
| Diablo Clone | Blood from a map boss, a soul from an act boss and a Black Soulstone from Uber Tristram or a triple-boss clear |
| Lucion | One ingredient each from a Twin, an evil mercenary squad and a multi-boss clear |
| Rathma and Mendeln | A splinter from the Malus stand, a jawbone from Treasure chests and a Torch fragment from the Forge or a cubed Torch |

Markets offer one random ingredient from depth 60. Keys and sigils cost 3 million gold, Clone and Lucion ingredients cost 4 million, and Rathma ingredients cost 5 million. Organs and Black Soulstones aren't for sale.

Select the Ancient statues you want to fight, then activate the altar. Each clear has one 5% chance to drop a random ingredient for a different Uber instead of a Horadric Scarab.

**To reroll a Hellfire Torch**, cube it with one Demonic Cube from Treasure Fallen. Both its class and stats reroll. Cubing a Torch alone turns it into a fragment.

### Boss drops

The last boss pays out once for the whole fight. Each extra act boss adds two corrupted items, one of which rolls unique. Other items have a base 25% unique chance before Magic Find, falling back to rare if none is eligible. Each room has one base 40% chance at a Transmutation Edict.

The shard counts and bonus drop chances below are base values through depth 99. At 199, shard stacks and bonus chances double, including the unique roll on Lucion’s amulet, Mirrors, Vials and exclusive uniques. Guaranteed items still drop once.

| Boss portal | Corrupted items | Guaranteed unique rolls | Worldstone Shards |
| --- | ---: | ---: | ---: |
| Single | 1–2 | 0 | 2–4 |
| Pair | 3–4 | 1 | 4–8 |
| Trio | 5–6 | 2 | 6–12 |

- **Uber Tristram:** The last of Mephisto, Diablo and Baal to die drops a Hellfire Torch and Black Soulstone. Nothing else drops. Kill the remaining minions to open the next Abyss portals. There’s no town portal.
- **Lucion:** One identified, corrupted and desecrated amulet. It has a 25% base chance to be a high-tier unique; otherwise it’s rare.

Magic Find doesn’t affect these extra drops:

| Item | Chance |
| --- | --- |
| Lilith’s Mirror | 1 in 670 per Treasure Fallen kill or per main boss at depth 65+ |
| Vial of Lightsong | 1 in 650 per main boss at any depth or on the first chest in each Treasure room |
| Overlord’s Helm, Dark Abyss, Itherael’s Path, Hadriel’s Hand or Aidan’s Scar | 1 in 200 for one of the five from Diablo Clone |
| The Third Eye, Band of Skulls or Cage of the Unsullied | 1 in 200 for one of the three after killing both Rathma and Mendeln |

### Tome upgrades

Carry the **Tome of Rememberance** through depth 5. Take the blue **Altar of Rememberance** portal to the Ancients’ Summit.

1. Choose one of up to three **Forgotton Inscriptions**. The blue tooltip line names the effect.
2. Cube the inscription with your Tome.
3. Put the Tome back in your charm inventory.

Each effect can be learned once. Its strength depends on your current depth, no matter when you learned it. Older unique Tomes won’t work in these recipes.

| Inscription | Depth 20 | Depth 60 | Depth 99 |
| --- | ---: | ---: | ---: |
| Magic Find | 40% | 120% | 198% |
| Experience | 4% | 12% | 19% |
| All Attributes | 13 | 29 | 43 |
| Maximum Life / Maximum Mana (each) | 5% | 15% | 24% |
| Faster Cast Rate / Increased Attack Speed / Faster Run Walk (each) | 5% | 15% | 24% |
| Faster Hit Recovery | 6% | 20% | 33% |
| Physical Damage Reduction | 5% | 13% | 20% |
| Bonus Attack Rating | 10% | 30% | 49% |
| Life Stolen / Mana Stolen (each) | 5% | 13% | 20% |
| All Resistances | 10 | 30 | 49 |
| Life and Mana After Each Kill | 3 / 3 | 7 / 7 | 10 / 10 |
| All Skills | 1 | 2 | 4 |
| Fire, Lightning, Cold or Poison Pierce (each) | +6% | +16% | +25% |

Every learned inscription gives at least +1 or +1% from depth 1. All Attributes starts at +5 and gains +2 every 5 depths. Life Steal, Mana Steal and Physical Damage Reduction start at +1% and gain +1% every 5 depths. Each elemental Pierce starts at +1% and gains +1% every 4 depths. All Skills starts at +1 and gains +1 every 33 depths. The pool has 20 effects, but only 13 summit maps are available in one run.

[<img src="https://abyss.elipleaner.com/gallery/items/tome-depth-99.webp" alt="Tome of Rememberance with elemental Pierce at depth 99, including 198% Magic Find and 19% experience" width="380">](https://abyss.elipleaner.com/gallery/items/tome-depth-99.webp)

## Roguelike items

Right-click an **Edict**, then click an unopened portal. A **Transmutation Edict** rerolls it at random. Other Edicts target a particular destination or reward.

Matching items stack up to 50. You spend one only when the portal changes.

The Transmutation Edict has its own map icon and shares the Armorer’s Edict sound. You’ll hear it only when the portal changes.

If you roll a boss, the other portals disappear. Rerolling that same boss portal gives another boss. The effect ends when you enter: it doesn’t force the next set of exits.

| Item | Code | Rerolls the portal toward |
| --- | --- | --- |
| Transmutation Edict | `rrl` | A random reroll |
| Overlord's Edict | `qbs` | A boss zone |
| Mercantile Edict | `qmt` | A market |
| Sanctuary Edict | `qsh` | A shrine zone |
| Plunderer's Edict | `qch` | An unlocked Treasure zone |
| Armorer's Edict | `qeq` | Equipment rewards |
| Collector's Edict | `qso` | Socket bases, gems, runes and jewels |
| Relic Hunter's Edict | `qun` | Unique equipment |
| Regalia Edict | `qse` | Set equipment |
| Jeweler's Edict | `qjw` | Rings and amulets |
| Charmwright's Edict | `qcm` | Charms |

### Gear and display settings

Bonuses marked **based on run depth** appear with the other item properties, below any level requirement. Shops preview the current value. Equip the gear to get the bonus. At depth 3, a ring of Dawn adds 3% Magic Find on top of its other stats. The Tome and inscription scrolls show current bonus values. Press **8** to see active bonuses included in Advanced Stats. See the [wiki](https://abyss.elipleaner.com/docs/#tome-of-remembrance) for progression rates.

Press **8** for advanced stats or **Tab** for the automap (default bindings). In PD2 settings, you can show item levels and stat ranges, hide potions, and keep undiscovered or unowned items visible even when your filter would hide them.

Turn on **Always Show Items** for ground labels, **Experience Meter** for XP progress and **Buff Timers** for timed skill blocks beside Life. A loot filter can still hide items. The Abyss uses the offline interface only. Do not connect to PD2 Online.

### Loot filters

The default filter shows all items. Custom filters may hide Edicts because they count as scrolls.

To keep all 31 custom items visible under their original names:

1. Back up the active filter in your copied installation. If `ProjectD2\loot.filter` is a link, edit the file it points to. Keep personal edits in `ProjectD2\filters\local` and select that filter in the PD2 launcher so updates won’t overwrite them.
2. Paste the [Roguelike rules](roguelike-filter-rules.txt) at the **top** of the file, before any hide or rename rules. Keep the rest of your filter.
3. Save the file. In game, turn on **Enable Loot Filter** and reload the filter (default: **Numpad 0**).

Still missing an item? Try **Show All Items** or temporarily disable the filter. See the [PD2 filter guide](https://wiki.projectdiablo2.com/wiki/Item_Filtering) for controls and rule order.

## Updates and troubleshooting

Close Diablo II, select the same game copy in the launcher and click **Play** while online. The updater leaves your character saves and run files untouched.

For launcher updates, follow the [Install instructions](#install). After the first online update, the launcher checks the saved signature and game DLL even when you’re offline.

Each [release](https://github.com/epleaner/pd2-abyss/releases/latest) includes [SHA-256 checksums](https://github.com/epleaner/pd2-abyss/releases/latest/download/SHA256SUMS) and a [Microsoft Defender scan report](https://github.com/epleaner/pd2-abyss/releases/latest/download/defender-scan.json). Before running the launcher, compare `Get-FileHash .\The-Abyss.exe -Algorithm SHA256` in PowerShell with the matching checksum. A clean scan can’t guarantee that another antivirus or a runtime check won’t flag the mod.

The Ed25519 signature in `release-manifest.json.sig` covers `release-manifest.json`, including the checksums and scan report hashes. The launcher checks the mod archive against both the signed manifest and GitHub. The [verification key](standalone/release_signature.py) is built into the launcher. If verification fails, don’t disable protection or use an older launcher.

| Problem | What to do |
| --- | --- |
| Launcher rejects the folder | Select the full Diablo II folder, not `ProjectD2`. Check for Season 14 Patch #2 and use a short path with only ASCII characters. |
| “Required authenticated map archive differs” | Get the [latest launcher](https://github.com/epleaner/pd2-abyss/releases/latest/download/The-Abyss.exe), select the same copy and click **Play**. Starting with v0.8.60, the launcher checks the files inside map archives instead of requiring an exact archive size. |
| Antivirus flags a download or update | Leave protection on and don’t run or restore the flagged file. Report the antivirus product, detection name, affected filename, version and SHA-256 if available. Redact personal paths. The launcher and mod DLL are unsigned. |
| Filter link points to your original install | In the copied PD2 launcher, select a filter inside the copy’s `ProjectD2\filters` folder. Leave the original alone. |
| No entrance after switching characters | Save and exit, quit Diablo II completely, then click **Play** in the launcher and load the character again. |
| Stuck on resume or unable to target monsters | Update to v0.8.57 or later. Choose **Return to the Abyss** to restart at the same depth on a replacement map. |

**Older saves:** v0.8.58 can read older routes, but earlier versions can’t resume a run saved in the new format. Characters carrying an inscription from before v0.8.21 may fail to load with “bad inventory data.” The launcher doesn’t migrate those saves.

## Source and notices

The [latest release](https://github.com/epleaner/pd2-abyss/releases/latest) includes the launcher and native source archives. For third-party notices, open **Licenses** in the launcher.

Diablo II artwork © Blizzard Entertainment. This fan-made project is not affiliated with or endorsed by Blizzard.
