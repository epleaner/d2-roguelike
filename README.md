# PD2 Roguelike

An offline roguelike mode for Project Diablo 2. Start a run in the Abyss, clear compact areas, and choose where to go next. Build your character as you descend; the route, enemies, and rewards change from run to run.

**Requires Windows, classic Diablo II: Lord of Destruction, and Project Diablo 2 Season 14 Patch #2.** This is not a Diablo II: Resurrected mod.

**Single Player only.** The mod does not block PD2 Online, and connecting with it installed may put your account at risk.

## The run

The [release tables](https://abyss.elipleaner.com/tables) show portal odds, monster health, loot roll chances, and how rewards change with depth. Each loot table identifies what triggers the roll: a chance per chest slot is not a chance per monster kill. The tables come from the native source shipped with the release; download `abyss-tables.json` from the same release for offline use.

- The Rogue Encampment is a hub with no wilderness exit. Use the Abyss entrance to start or resume a run. Your character plays their original Den of Evil entry line when they arrive.
- The first Zombie drops a Tome of Rememberance, a Horadric Cube, and a Horadric Almanac. Other monsters have an extra chance to drop a Minor Mana Potion through depth 10, highest at depth 1. You do not start with an Almanac, including after death.
- After a combat clear, pick from up to three one-way portals, arranged together when space permits. Monster labels show the map size, density (when not normal), area level, modifiers, and reward.
- Campaign bosses and minibosses can appear from depth 5 when their native level allows it. Map bosses enter the pool at depth 80 and Ubers at depth 85. The main boss drops 1–3 corrupted items. Each rolls separately (75% rare, 25% unique before Magic Find and eligibility). The Talisman of Transmutation still rolls once per boss at 25%.
- Unique zones and corrupted boss rewards can roll unique throwing weapons, javelins, quivers and Embersworn when their levels allow.
- Diablo Clone has a 1 in 200 chance to drop one of Overlord’s Helm, Dark Abyss, Itherael’s Path, Hadriel’s Hand or Aidan’s Scar. Defeating both Rathma and Mendeln gives one 1 in 200 roll for The Third Eye, Band of Skulls or Cage of the Unsullied. Each item in its pool is equally likely. These drops are in addition to the usual trophy and corrupted rewards.
- Lilith’s Mirror has a 1 in 10,000 chance per Treasure Fallen kill and per main boss at depth 65 or higher. Vial of Lightsong has a 1 in 1,000 chance per main boss at any depth and on the first chest opened in each Treasure room. Magic Find does not affect these bonus rolls or boss-exclusive odds.
- Uber Tristram puts Uber Mephisto, Uber Diablo, and Uber Baal in one arena. The last one to die drops a Hellfire Torch and Black Soulstone even if minions are still alive. Clear the arena to unlock the next route. Lucion drops one identified corrupted and desecrated amulet: 75% rare, 25% high-tier unique.
- Each Market has an equal chance to appear in the Rogue Encampment, Lut Gholein, Kurast Docks, the Pandemonium Fortress, or Harrogath. The town stays the same when you resume. Only three merchants, Kashya, and three onward portals await you near the entrance. There’s no waypoint, stash, or other town services.
- Merchants get fresh stock when you enter a new Market. Akara sells wands, staves, scepters, daggers, clubs, and supplies. Anya sells jewelry, charms, circlets, and current-class gear. Larzuk sells socketable bases, runes, gems, and jewels. Alkor stocks all Craft Infusions on one tab and recipe-eligible weapons, armor, and jewelry on the other tabs. Shops can hide tabs with no eligible stock.
- Speaking to a market merchant restores your life. Kashya always offers all 13 native hireling variants: three each from Acts I–III and two each from Acts IV–V. Each costs 50,000 gold. Hiring a new recruit replaces your current hireling.
- Gain a level on each combat clear, in addition to normal monster experience. Equipment zones drop normal, magic and rare gear, not sets, uniques or runes. Baseline rare odds rise from 10% to 55% by depth 46. Markets do not sell sets or uniques. Gheed offers magic and rare weapons and armor.
- Unique and Set each make up 2% of monster choices when all six focuses are eligible. Each kill and the clear get one chance at the listed reward: Unique 2.5%, Set 4%, Jewelry 6%, Charms 8%. A miss drops nothing. Named gear uses actual level requirements and individual rarity, with lower odds for exceptional and elite uniques. Your class doesn't influence drops.
- Magic Find has diminishing returns. At +200%, Unique and Set chances increase to 3.75% and 6%. It also improves rare Equipment rolls, accessory quality and the chance a boss reward is unique. Rare maps add 50 effective Magic Find to Equipment quality rolls.
- **Fortune** improves the reward on the portal. Equipment rolls more rares, Socketables has a separate chance for an extra rune per ordinary kill, and Unique, Set, Jewelry and Charms have better drop odds per kill and on clear. Bonuses add percentage points after Magic Find: a 2.50% chance with +0.25% becomes 2.75%. Changing the reward with an Edict recalculates the bonus.
- On Socketables portals, map Magic Find becomes extra rune chance. Monster XP applies to kills, not the guaranteed clear level. At character level 99 it becomes a reward bonus instead. Elevated stops at area level 99.
- Socketed gear rolls two sockets up to the base’s native maximum. Socketables-zone gems are all Perfect from depth 35. Socketables and Treasure Fallen can roll runes one rank earlier, capped at Zod. With every rank available, 4% of their rune rolls are Vex or higher, compared with 2% elsewhere.
- Some rings, amulets, and boots can grant magic find or monster experience per run depth. Each affix adds 1% per entered zone, up to 99%; equipped bonuses stack. The experience affix does not increase the guaranteed level from a combat clear.
- The Tome of Rememberance is a normal-quality charm with its own base item and dark tome artwork. It starts with +1 to all resistances per two run depths, up to +30 at depth 60. Find a Forge portal to choose an inscription, then cube that inscription with the Tome to add its depth-scaled effect. Each effect can be added once, in any order. Keep the Tome in the charm inventory for the effects to work. Hover over the Tome to see all its current bonuses. The tooltip uses shorter labels only when the full list would not fit. The values read zero outside a run.
- Use a reroll item or an Edict on an unopened portal to change that choice. If the reroll creates a boss, it replaces the other forward choices; a boss portal cannot become a non-boss portal.
- After a kill, chat shows how many monsters remain in the area, including monsters you haven't encountered yet. The final kill doesn't print a count.

Sanctuary opens in an Upper Kurast temple courtyard. Five shrines—experience, stamina, skill, and two random shrines—surround the well and chest. The unlocked chest holds 4–10 rejuvenations. Full rejuvenations gradually replace regular ones and make up the entire supply from character level 65.

Treasure brings you to the palace in Lut Gholein. Each of five unlocked chests gives 1–3 items and 1–3 gold piles, with a separate chance at a Talisman or Edict. The first chest you open also gives 1–5 Worldstone Shards for the whole room.

### Optional encounters

From depth 5, look for the Armory at Harrogath’s smithy, Evil Urns in the Halls of Vaught and The Smith at the Barracks forge. Imbue opens in the Pandemonium Fortress, empty except for the altar and three onward portals. Treasure Fallen still uses random small maps. All five let you leave without collecting the reward.

**Armory.** Two weapon racks face two armor stands. Each drops one identified rare. It gets the best roll within each selected affix’s range, not necessarily the highest affix tier.

**Evil Urns.** Five urns form a ring. Each has an equal chance to release six champions or one unique monster with five minions. Kill every member of a pack to earn one random Craft Infusion. Open one urn at a time or fight several packs together.

**Imbue.** Click the Imbue Altar, the curved black shrine with a white light. Pick an eligible item from your backpack and place it in the slot. Click the check mark to imbue, or cancel to keep the item and the altar use. When the light goes out, pick up the result **on the ground beside the altar**. It keeps the base, ethereal status, and **original item level**—a low-level item does not inherit the zone’s level. It replaces all old modifiers with an Armory-style rare and one random high-rarity corruption appropriate for that base. This also replaces unique, set, crafted, and existing corruption bonuses. Runewords, quest items, and items with anything in their sockets are protected. Each altar allows one successful imbue.

**Horadric Malus.** The Smith guards his stand. Kill him, then click the stand for **1–3 items total**. Each starts as a Larzuk’s Puzzlepiece and independently rolls to become a Puzzlebox: no boxes at depth 5, a 50% chance per item at depth 52, and all boxes from depth 99. At intermediate depths a single stand can give both. Killing The Smith alone does not collect the reward.

**Treasure Fallen.** Chase two or three fleeing Treasure Fallen through crossfire from four towers: fireballs, Ice Bolt, Charged Bolt, and Andariel’s Poison Bolt. Each runner carries four one-cell treasures: runes, jewels, Larzuk’s Puzzlepieces, Demonic Cubes, or Craft Infusions. It spills one at half health and the rest on death; a one-shot drops all four.

### Death and item restrictions

Softcore death ends the run and resets the character to level one with its starting attributes and no invested or unspent stat or skill points. Run equipment and inventory are lost; the character receives and equips its class starting gear again. The current pool of areas is finite.

Town Portal and Identify scrolls and tomes do not drop and are not sold by merchants. Only the new Tome of Rememberance base can receive depth upgrades; previous unique Tomes are not supported by these recipes.

### Tome upgrades

Look for the blue **Altar of Rememberance** portal among the random route choices. On the Ancients' Summit, activate one of up to three **Forgotton Inscription** choices to receive a one-slot inscription with dark grayscale Town Portal scroll art. The blue line in its tooltip names the effect. The other choices become inactive. Exit portals favor the opposite triangle inside the circle; if that layout is blocked, they use reachable positions instead, with fewer exits if space is tight.

| Inscription | Effect | Bonus at depths 20 / 40 / 60+ |
| --- | --- | --- |
| Magic Find | Magic find | 20% / 40% / 60%, continues to 99% |
| Experience | Monster experience | 20% / 40% / 60%, continues to 99% |
| All Attributes | All attributes | 3 / 6 / 9 |
| Maximum Life | Maximum life | 5% / 10% / 15% |
| Maximum Mana | Maximum mana | 5% / 10% / 15% |
| Faster Cast Rate | Faster cast rate | 5% / 10% / 15% |
| Increased Attack Speed | Increased attack speed | 5% / 10% / 15% |
| Faster Run Walk | Faster run/walk | 5% / 10% / 15% |
| Faster Hit Recovery | Faster hit recovery | 8% / 16% / 24% |
| Physical Damage Reduction | Physical damage reduced | 1% / 2% / 3% |
| Bonus Attack Rating | Bonus attack rating | 10% / 20% / 30% |
| Life Stolen | Life stolen per hit | 1% / 2% / 3% |
| Mana Stolen | Mana stolen per hit | 1% / 2% / 3% |

Except for magic find and monster experience, upgrade bonuses cap at depth 60.

## Roguelike items

**Talisman of Transmutation** (`rrl`) rerolls one unopened portal at random. Right-click the Talisman to activate it, then click the portal you want to change.

**Edicts** work the same way, but let you choose what the new offer focuses on:

| Item | Code | Rerolls the portal toward |
| --- | --- | --- |
| Overlord's Edict | `qbs` | A boss zone |
| Mercantile Edict | `qmt` | A market |
| Sanctuary Edict | `qsh` | A shrine zone |
| Plunderer's Edict | `qch` | An unlocked Treasure zone |
| Armorer's Edict | `qeq` | Equipment rewards |
| Collector's Edict | `qso` | Socketed gear, gems, runes, and jewels |
| Relic Hunter's Edict | `qun` | Unique equipment |
| Regalia Edict | `qse` | Set equipment |
| Jeweler's Edict | `qjw` | Rings and amulets |
| Charmwright's Edict | `qcm` | Charms |

**Aura elixirs** are paused. They do not drop and are not sold.

### Loot filters

The default filter has no hide rules. A third-party filter may hide or rename these items; the Talisman and Edicts use the scroll type.

To keep all **31 Roguelike items** visible with their normal names in your existing custom filter, use the opt-in [copy-paste rules](roguelike-filter-rules.txt):

1. In your copied Diablo II installation, find the filter currently selected in the PD2 launcher. Back up that filter first. If `ProjectD2\loot.filter` is a link to a file under `ProjectD2\filters`, edit the selected filter file it points to, not a replacement `loot.filter`. PD2 recommends keeping personal edits in `ProjectD2\filters\local` and selecting that local filter in the launcher so public filter updates do not overwrite them.
2. Copy the **contents** of `roguelike-filter-rules.txt` into the **top** of your existing filter, before any hide, rename, or catch-all rules that might match these items. Do not install the snippet by itself as a new filter: it does not contain your other rules and cannot preserve their behavior alone. Leave the rest of your filter unchanged.
3. Save the selected filter file and reload it in game (default hotkey **Numpad 0**, configurable in Configure Controls). Make sure **Enable Loot Filter** is on. If an item is still missing, try the **Show All Items** filter level or temporarily disable the loot filter.

The Roguelike launcher does **not** automatically modify your selected filter or paste these rules. The rules match only the 31 released custom item codes; other items continue through your existing rules. See the [PD2 filter guide](https://wiki.projectdiablo2.com/wiki/Item_Filtering) for syntax, rule order, filter selection, and reload controls.

## Install

1. Install classic Diablo II: Lord of Destruction and **Project Diablo 2 Season 14 Patch #2** on Windows. Other PD2 patches and Diablo II: Resurrected are not supported.
2. Close the game. Make a copy of the entire Diablo II folder, including `ProjectD2`. The launcher modifies the folder you select, so use the copy if you want to keep your original installation unchanged.
3. Download **[PD2-Roguelike.exe](https://github.com/epleaner/d2-roguelike/releases/latest)** from the latest release and put it in the copied Diablo II folder, alongside `ProjectD2`.
4. Run the launcher and select the copied folder if it isn't already selected. Click **Play**. The first install needs an internet connection.
5. On the **The Abyss** title screen, choose **Single Player**. The entrance appears automatically in town. Click **Enter the Abyss** to begin.

Windows may warn about the launcher because it is unsigned. **Updating from v0.8.43?** Close the game and click **Play** in your existing launcher. This gameplay update uses the same executable and title artwork.

## Save and resume

Use **Save and Exit** to pause a run. Load the same character in a new Single Player game and click **Return to the Abyss**. An interrupted area starts over, and items left on the ground are not saved.

**Compatibility with earlier releases:** Characters carrying an inscription from before v0.8.21 may fail to load with “bad inventory data.” Existing saves are not deleted or automatically migrated. Back them up before updating.

After a Softcore death, return to town and a new entrance opens automatically. Close the game completely before using the launcher again.

## Updates and troubleshooting

**No Abyss entrance after switching characters?** If you used **Save and Exit** and picked another character without closing Diablo II, the town portal may not appear. Use **Save and Exit**, quit Diablo II completely, then click **Play** in the Roguelike launcher and load that character again.

The launcher checks for mod updates when you click **Play**. If the update service is unavailable, it reports the error and can still launch a valid existing installation. Updates retain character saves and route snapshots on disk, but see the inscription compatibility warning above before updating.

The launcher checks the game files against the supported version. If it rejects your installation, check that it is S14 Patch #2 and that you selected the full Diablo II folder, not just `ProjectD2`. Use a short path containing only ASCII characters.

The launcher accepts a `ProjectD2\loot.filter` link only when it points to a regular filter file inside the copied installation's `ProjectD2\filters` folder. If a copied link still points to your original installation, select a local filter in the copied PD2 launcher so it creates a link within the copy; do not change the original installation's filter.

## Source and notices

The [release](https://github.com/epleaner/d2-roguelike/releases/latest) includes corresponding launcher and native source archives. Third-party notices are available from **Licenses** in the launcher. The launcher artwork contains an image from Diablo II, copyright Blizzard Entertainment. This fan-made project is not affiliated with or endorsed by Blizzard.

Native run-depth effects are listed in `native-source/BH/RoguelikeDepthMagic.h`. Tome upgrades also require a compatible saved marker and cube recipe; equipment affixes additionally require authenticated statless affix rows. New effects need in-game and save/reload verification.
