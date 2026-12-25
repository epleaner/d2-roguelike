# The Abyss

A single-player roguelike for Project Diablo 2.

[Install](#install) · [Portals](#portals) · [Tome of Remembrance](#tome-of-remembrance) · [Transmutation Edicts](#transmutation-edicts) · [Ubers](#ubers) · [Loot filters](#loot-filters) · [Troubleshooting](#updates-and-troubleshooting)

| [Hunt for uniques](#portals) | [Farm runes](#portals) |
| --- | --- |
| [![Rare portal: monsters deal 21% more physical damage, with a bonus to unique drops](https://abyss.elipleaner.com/gallery/zones/unique-rare.webp)](https://abyss.elipleaner.com/gallery/zones/unique-rare.webp) | [![Socket bases, gems, runes and jewels portal](https://abyss.elipleaner.com/gallery/zones/socketables-magic.webp)](https://abyss.elipleaner.com/gallery/zones/socketables-magic.webp) |
| **[Choose a Tome upgrade](#tome-of-remembrance)** | **[Use the Hellforge](#portals)** |
| [![Increased Attack Speed inscription on the Ancients’ Summit](https://abyss.elipleaner.com/gallery/encounters/summit.webp)](https://abyss.elipleaner.com/gallery/encounters/summit.webp) | [![A sword in the Hellforge before its modifiers are replaced](https://abyss.elipleaner.com/gallery/encounters/imbue-offering.webp)](https://abyss.elipleaner.com/gallery/encounters/imbue-offering.webp) |

[More screenshots](https://abyss.elipleaner.com/gallery/) · [Join the Discord](https://discord.gg/esbR8chxTN) for release announcements, bug reports, and feature requests.

## Install

Requires Windows and [Project Diablo 2](https://www.projectdiablo2.com/download) Season 14 Patch #2.

**Single Player only.** Connecting to PD2 Online with the mod installed puts your account at risk.

[Download The-Abyss.exe](https://github.com/epleaner/pd2-abyss/releases/latest/download/The-Abyss.exe)

1. Close the game and copy the entire Diablo II folder, including `ProjectD2`.
2. Put the launcher in the copy, next to `ProjectD2`.
3. Run the launcher, select the copy and click **Play**. The first install requires internet access.
4. [Set up a loot filter](#loot-filters).

To update, close the game and click **Update launcher**. After it restarts, select the same copy and click **Play** while online. Updates leave your saves and run progress intact. [Release notes](https://github.com/epleaner/pd2-abyss/releases/latest)

**Installed mod** shows the version in the selected folder. If a newer version is available, you’ll see it next to **Update mod**. Click it to update without starting the game. The launcher version appears in the title bar.

Windows may warn you because the launcher has no Windows publisher certificate. The launcher verifies signed mod and launcher updates. [Checksums](https://github.com/epleaner/pd2-abyss/releases/latest/download/SHA256SUMS) · [Defender scan](https://github.com/epleaner/pd2-abyss/releases/latest/download/defender-scan.json)

Using Lutris or Wine? Choose **Play in Wine**. Read the [Wine setup notes](#wine-setup-notes) before enabling Windows 7 mode. Linux support is experimental.

Seeing “Required authenticated map archive differs”? Replace the old launcher with the download above, select the same copy and click **Play**. The new launcher checks the files inside map archives instead of requiring an exact archive size.

Diablo II artwork © Blizzard Entertainment. This fan-made project is not affiliated with or endorsed by Blizzard or by the Project Diablo II team.

### Wine setup notes

Run the launcher in the same 64-bit Wine prefix as PD2, with 32-bit game support. Use a short ASCII path such as `C:\Games\Abyss`. Close the game in every prefix first: the launcher cannot see processes in another prefix.

Choose **Play in Wine** to start with sound enabled. The window maximizes after the intro. If prompted, confirm Windows 7 mode. This setting applies to every `Game.exe` in that prefix, not to the launcher or the entire prefix. To undo it, open **winecfg → Applications**, select `Game.exe` and restore the previous Windows version. Regular **Play** keeps the standard graphics and sound options but does not reset Wine settings.

## Portals

| Portal | Description |
| --- | --- |
| Monster <br><a href="https://abyss.elipleaner.com/gallery/zones/equipment-rare.webp"><img src="https://abyss.elipleaner.com/gallery/zones/equipment-rare.webp" alt="Hell Temptress of Tangerine. Medium Area. Magic Find +52%. Gold Find +52%. Monsters have +8% Magic Absorb. Monsters have +2518 Life Regeneration. Rare gear chance +2.61%. Reward: Equipment." width="260"></a> | <p>Monster portals can roll normal, magic, or rare, borrowing from PD2’s map system.</p><p>Monster portals can roll with different reward types, which informs what drops from monsters in that zone:</p><ul><li>Equipment: general loot</li><li>Socket bases, gems, runes and jewels: Bases with open sockets, gems, runes, and jewels only</li><li>Unique gear</li><li>Set gear</li><li>Jewelry</li><li>Charms</li></ul><p>Starting at depth 51, your corrupted twin has a chance of appearing in monster zones. At depth 100, a second corrupted character has a chance of appearing as well.</p><p>Starting at depth 80, corrupted mercenaries have a chance of appearing in monster zones.</p> |
| Boss <br><a href="https://abyss.elipleaner.com/gallery/zones/boss.webp"><img src="https://abyss.elipleaner.com/gallery/zones/boss.webp" alt="Andariel in gold above a red portal." width="260"></a> | <p>May contain act bosses or mini-bosses.</p><p>Bosses and mini-bosses drop corrupted items and worldstone shards.</p><p>At depth 60, there is a chance for two act bosses to appear together. At depth 80, there is a chance for three act bosses to appear together.</p> |
| Market <br><a href="https://abyss.elipleaner.com/gallery/zones/market.webp"><img src="https://abyss.elipleaner.com/gallery/zones/market.webp" alt="Market in green above the selected red portal." width="260"></a> | <p>Contains three random merchants selling wares, as well as Kashya, who provides hirelings for 50,000 gold.</p><p>Every hireling type from all acts is available from level 1.</p><table><thead><tr><th>Merchant</th><th>Stock</th></tr></thead><tbody><tr><td>Akara <br><a href="https://abyss.elipleaner.com/gallery/market/akara.webp"><img src="https://abyss.elipleaner.com/gallery/market/akara.webp" alt="Akara’s wand selection with the price and bonuses of the rare Doom Song Lich Wand." width="90"></a></td><td>Wands, staves, scepters, daggers, clubs, and supplies</td></tr><tr><td>Charsi <br><a href="https://abyss.elipleaner.com/gallery/market/charsi.webp"><img src="https://abyss.elipleaner.com/gallery/market/charsi.webp" alt="The Weapons tab holds axes, swords, bows and a hammer." width="90"></a></td><td>Weapons</td></tr><tr><td>Anya <br><a href="https://abyss.elipleaner.com/gallery/market/anya.webp"><img src="https://abyss.elipleaner.com/gallery/market/anya.webp" alt="A full ten-by-ten grid of jewelry beside the Charms, Circlets and Class Gear tabs." width="90"></a></td><td>Jewelry, charms, circlets and class-specific gear</td></tr><tr><td>Larzuk <br><a href="https://abyss.elipleaner.com/gallery/market/larzuk.webp"><img src="https://abyss.elipleaner.com/gallery/market/larzuk.webp" alt="Larzuk’s armor bases include shields, skull helms and body armor." width="90"></a></td><td>Socketable bases, runes, gems and jewels</td></tr><tr><td>Alkor <br><a href="https://abyss.elipleaner.com/gallery/market/alkor.webp"><img src="https://abyss.elipleaner.com/gallery/market/alkor.webp" alt="Seven Craft Infusions and the Bountiful Craft Infusion tooltip explaining how to use it in the cube." width="90"></a></td><td>Craft Infusions and crafting bases</td></tr><tr><td>Gheed <br><a href="https://abyss.elipleaner.com/gallery/market/gheed.webp"><img src="https://abyss.elipleaner.com/gallery/market/gheed.webp" alt="Gheed’s Gamble tab shows an unidentified Long Battle Bow for 1,000,000 gold." width="90"></a></td><td>Five unidentified items. Each costs 1 million gold and rolls a unique. Exceptional bases unlock at depth 35, Elite at 65.</td></tr><tr><td>Kashya</td><td>All 13 mercenary types, 50,000 gold each</td></tr></tbody></table> |
| Altar of Rememberance <br><a href="https://abyss.elipleaner.com/gallery/zones/altar-of-rememberance.webp"><img src="https://abyss.elipleaner.com/gallery/zones/altar-of-rememberance.webp" alt="Altar of Rememberance in blue above the selected red portal." width="260"></a> | <p>Contains three Forgotten Inscriptions.</p><p>Forgotten Inscriptions are used to add depth-based bonuses to your [Tome of Remembrance](#tome-of-remembrance).</p> |
| Sanctuary <br><a href="https://abyss.elipleaner.com/gallery/zones/sanctuary.webp"><img src="https://abyss.elipleaner.com/gallery/zones/sanctuary.webp" alt="Sanctuary in purple above the selected red portal." width="260"></a> | <p>Contains five shrines, a well, and a chest full of rejuvenation potions.</p> |
| Treasure <br><a href="https://abyss.elipleaner.com/gallery/zones/treasure.webp"><img src="https://abyss.elipleaner.com/gallery/zones/treasure.webp" alt="Treasure in orange above the selected red portal." width="260"></a> | <p>Contains chests filled with gear, worldstone shards, and gold.</p> |
| Armory <br><a href="https://abyss.elipleaner.com/gallery/zones/armory.webp"><img src="https://abyss.elipleaner.com/gallery/zones/armory.webp" alt="Armory in gold above the selected red portal." width="260"></a> | <p>Contains weapon and armor racks holding rare gear.</p><p>Higher likelihood of class-specific gear.</p> |
| Evil Urns <br><a href="https://abyss.elipleaner.com/gallery/zones/evil-urns.webp"><img src="https://abyss.elipleaner.com/gallery/zones/evil-urns.webp" alt="Evil Urns in red above the selected red portal." width="260"></a> | <p>Contains evil urns.</p><p>Packs have a high likelihood of dropping Craft Infusions.</p> |
| Treasure Fallen <br><a href="https://abyss.elipleaner.com/gallery/zones/treasure-fallen.webp"><img src="https://abyss.elipleaner.com/gallery/zones/treasure-fallen.webp" alt="Treasure Fallen in orange above the selected red portal." width="260"></a> | <p>Contains treasure fallen and elemental turrets.</p> |
| Horadric Malus <br><a href="https://abyss.elipleaner.com/gallery/zones/horadric-malus.webp"><img src="https://abyss.elipleaner.com/gallery/zones/horadric-malus.webp" alt="Horadric Malus in gold above the selected red portal." width="260"></a> | <p>Contains the horadric stand, guarded by the Smith.</p><p>The stand drops puzzle pieces and puzzle boxes.</p> |
| Hellforge <br><a href="https://abyss.elipleaner.com/gallery/zones/imbue.webp"><img src="https://abyss.elipleaner.com/gallery/zones/imbue.webp" alt="Hellforge in gold above the selected red portal." width="260"></a> | <p>Contains a hellforge, allowing you to reroll an item as a corrupted rare with strong affixes.</p> |
| Ubers <br><a href="https://abyss.elipleaner.com/gallery/zones/uber-ubtm.webp"><img src="https://abyss.elipleaner.com/gallery/zones/uber-ubtm.webp" alt="A red exit transformed into the Uber Tristram portal." width="260"></a> | <p>See [Ubers](#ubers).</p> |

## Tome of Remembrance

<a href="https://abyss.elipleaner.com/gallery/items/tome-depth-16.webp"><img src="https://abyss.elipleaner.com/gallery/items/tome-depth-16.webp" alt="Depth 16 Tome with 16% experience and Magic Find. Life steal, mana steal and physical damage reduction each grant 4%." width="360"></a> <a href="https://abyss.elipleaner.com/gallery/items/forgotton-inscription-magic-find.webp"><img src="https://abyss.elipleaner.com/gallery/items/forgotton-inscription-magic-find.webp" alt="An inventory scroll shows Magic Find in blue above Forgotton Inscription. Cube it with the Tome of Rememberance to grant the Magic Find bonus based on run depth." width="360"></a>

The Tome of Remembrance is a new item added to The Abyss, dropped when you begin a run. As you progress through the Abyss, you will encounter Altars of Remembrance. These altars contain Forgotten Inscriptions, which provide depth-based bonuses for your character. The following Forgotten Inscriptions are available:

| Forgotten Inscription | Bonus |
| --- | --- |
| Magic Find | +1% per depth |
| Experience | +1% per depth |
| All Attributes | +2 every 5 depths |
| Maximum Life | +1% every 4 depths |
| Maximum Mana | +1% every 4 depths |
| Faster Cast Rate | +1% every 4 depths |
| Increased Attack Speed | +1% every 4 depths |
| Faster Run Walk | +1% every 4 depths |
| Faster Hit Recovery | +1% every 2 depths |
| Physical Damage Reduction | +1%, +1% every 5 depths |
| Bonus Attack Rating | +1% every 2 depths |
| Life Stolen | +1%, +1% every 5 depths |
| Mana Stolen | +1%, +1% every 5 depths |
| All Resistances | +1 every 2 depths |
| Life and Mana After Each Kill | Life +1, +1 every 10 depths<br>Mana +1, +1 every 20 depths |
| All Skills | +1, +1 every 33 depths |
| Fire Pierce | +1%, +1% every 5 depths |
| Lightning Pierce | +1%, +1% every 5 depths |
| Cold Pierce | +1%, +1% every 5 depths |
| Poison Pierce | +1%, +1% every 5 depths |

All inscriptions start at +1 or +1% at depth 1. Bonuses round down to the nearest whole number, with a minimum of 1, and stop increasing at depth 99.

## Transmutation Edicts

<a href="https://abyss.elipleaner.com/gallery/items/transmutation-edict.webp"><img src="https://abyss.elipleaner.com/gallery/items/transmutation-edict.webp" alt="Transmutation Edict: right-click to activate, then click an open portal to reroll it at random." width="360"></a> <a href="https://abyss.elipleaner.com/gallery/items/mercantile-edict.webp"><img src="https://abyss.elipleaner.com/gallery/items/mercantile-edict.webp" alt="Mercantile Edict in the inventory. Rerolls a portal to a merchant zone. Right-click to activate, then click an open portal to reroll." width="360"></a>

Edicts are new items that allow a player to reroll portals as specific types, allowing for targeted farming and influencing your run. The following Edicts are available:

| Edict | Portal | Reward type |
| --- | --- | --- |
| Transmutation Edict | Random | Random |
| Overlord’s Edict | Boss | — |
| Mercantile Edict | Market | — |
| Sanctuary Edict | Sanctuary | — |
| Plunderer’s Edict | Treasure | — |
| Armorer’s Edict | Monster | Equipment |
| Collector’s Edict | Monster | Socket bases, gems, runes and jewels |
| Relic Hunter’s Edict | Monster | Unique gear |
| Regalia Edict | Monster | Set gear |
| Jeweler’s Edict | Monster | Jewelry |
| Charmwright’s Edict | Monster | Charms |

## Ubers

Uber encounters are unchanged from PD2, but the access requirements have been adapted to fit the gameplay of The Abyss. Starting at depth 60, uber ingredients have a chance of dropping.

Once you have collected the required materials and cubed them together, the final uber item can be used to reroll a portal to that corresponding uber zone, similar to Edicts.

| Destination | Ingredients and where to find them | Cube result |
| --- | --- | --- |
| Uber Tristram | <p>Instead of needing a key set to open a mini uber, each key allows you to reroll a portal to a corresponding mini uber.</p><p>**Key of Terror → Lilith → Diablo’s Horn**<br>Find the key by clearing Evil Urns.</p><p>**Key of Hate → Uber Izual → Mephisto’s Brain**<br>Find the key by clearing Treasure Fallen.</p><p>**Key of Destruction → Uber Duriel → Baal’s Eye**<br>Find the key by killing the Smith in Horadric Malus.</p> | Cube Diablo’s Horn, Mephisto’s Brain and Baal’s Eye to make a **Pandemonium Talisman**. <br><a href="https://abyss.elipleaner.com/gallery/items/uber-ubtm.webp"><img src="https://abyss.elipleaner.com/gallery/items/uber-ubtm.webp" alt="Pandemonium Talisman in the inventory. Right-click the item, then click a portal for Uber Tristram." width="260"></a> <p>Hellfire Torches can be rerolled with a Demonic Cube from Treasure Fallen.</p> |
| Uber Ancients | <p>**Sigil of Madawc:** Can be found by clearing Socket bases, gems, runes and jewels or Charms zones.</p><p>**Sigil of Talic:** Can be found by clearing Equipment or Unique gear zones.</p><p>**Sigil of Korlic:** Can be found by clearing Set gear or Jewelry zones.</p> | Cube all three sigils to make a **Relic of the Ancients**. <br><a href="https://abyss.elipleaner.com/gallery/items/uber-uba.webp"><img src="https://abyss.elipleaner.com/gallery/items/uber-uba.webp" alt="Relic of the Ancients in the inventory. Right-click the item, then click a portal for Uber Ancients." width="260"></a> |
| Diablo Clone | <p>**Pure Demonic Essence:** Can be found by killing a map boss.</p><p>**Prime Evil Soul:** Can be found by killing an act boss.</p><p>**Black Soulstone:** Can be found by clearing Uber Tristram or killing three act bosses together.</p> | Cube all three to make a **Vision of Terror**. Use it to reroll a portal to Diablo Clone. <br><a href="https://abyss.elipleaner.com/gallery/items/uber-dcma.webp"><img src="https://abyss.elipleaner.com/gallery/items/uber-dcma.webp" alt="Vision of Terror in the inventory. Right-click the item, then click a portal for Diablo Clone." width="260"></a> |
| Lucion | <p>**Demonic Insignia:** Can be found by killing your corrupted twin.</p><p>**Talisman of Transgression:** Can be found by killing a group of corrupted mercenaries.</p><p>**Flesh of Malic:** Can be found by killing two or three act bosses together.</p> | Cube all three to make a **Shadow of Hatred**. <br><a href="https://abyss.elipleaner.com/gallery/items/uber-luca.webp"><img src="https://abyss.elipleaner.com/gallery/items/uber-luca.webp" alt="Shadow of Hatred in the inventory. Right-click the item, then click a portal for Lucion." width="260"></a> |
| Rathma and Mendeln | <p>**Splinter of the Void:** Can be found at the horadric stand in Horadric Malus.</p><p>**Trang-Oul’s Jawbone:** Can be found in Treasure chests.</p><p>**Hellfire Ashes:** Can be found at the Altar of Rememberance or by cubing a Hellfire Torch by itself.</p> | Cube all three to make a **Voidstone**. <br><a href="https://abyss.elipleaner.com/gallery/items/uber-rtma.webp"><img src="https://abyss.elipleaner.com/gallery/items/uber-rtma.webp" alt="Voidstone in the inventory. Right-click the item, then click a portal for Rathma and Mendeln." width="260"></a> |

## Loot filters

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
