# Market Pricer

A PoE Fixer plugin for Path of Exile 2. It shows prices on dropped items, in the inventory, the stash, your own merchant tabs, the Ritual window, shops, chests and on the Runeshape (Expedition) panel. Items PoE Fixer has no price for, rares above all, are searched on the trade site when you ask for it: one item, the whole backpack or the stash. It sends no input to the game and does not use the clipboard.

## Install

1. In PoE Fixer open **Plugins > Plugin Manager > Add from GitHub** and enter `https://github.com/Shinoyami/MarketPricer`. New versions then show up there as updates; with automatic installing turned on in PoE Fixer's plugin update settings they install by themselves.
   By hand instead: close PoE Fixer and extract `MarketPricer.zip` from the [latest release](https://github.com/Shinoyami/MarketPricer/releases/latest) into its folder.
2. Turn on **Market Pricer** and turn off **Ninja Pricer**: both together would draw the same prices twice.
3. In the **Market** tab, choose your league if it is not the current softcore one.

## Reading the prices

| Shown | Meaning |
| --- | --- |
| `1.2 D` | The price PoE Fixer knows (currency and uniques without rolls) |
| `~1.2 D` | An estimate from what sellers ask for similar items; of a unique not searched yet, the poe.ninja price of its name |
| `~1.2 D+` | Your item is better than the ones it was compared with |
| `~1.2 D*` | Nobody sells one with as many empty prefixes and suffixes: it was searched without them |
| `...` | Waiting for its search |
| `?` | Nobody sells one like it |
| nothing | Worth next to nothing, or not searched |

## Price check window

Hover an item, or select it with the controller, in an open inventory, stash, shop or merchant tab and press **Ctrl + E**. A window opens with the item's modifiers: tick the ones that matter, set the lowest and highest numbers, choose how many of them an item must have, and press Search. Its empty prefixes and suffixes and its rune sockets have rows too; the empty ones are ticked at first, and when nobody sells one with them, the window searches once more without them and says so. It shows what sellers ask, the cheapest first, and can open the same search on the trade site. Esc closes it.

The shortcut is in the Market tab. Only one program can use a shortcut: if the PriceCheck plugin has the same one, change it in one of them. The game does not get the shortcut, nor the numbers typed into the window.

## Instant price check

Hover an item and press **F5** (with a controller: select it and press the **left stick in**, L3), or press the **Instant price check** button above the backpack and rest the cursor on an item. It is searched with all its modifiers, before everything else that waits. An item that has a price already is searched again. Unique jewels that grant passives, such as Pale Sovereign's Demand, Flesh Crucible or From Nothing, are searched by those passives only, not by their numbers. If the trade site gives no price, a short message says why.

The key and the controller buttons are in the Market tab. The game gets them too, so choose some it does not use. The controller needs to be one that Windows sees as an Xbox controller.

## Price check inventory

Press **Price check inventory** above the backpack, or **F9**: every item the price list does not know is searched, one after the other, but no waystones. You can close the inventory right after, the search goes on.

## Speed

The trade site allows about 30 searches in 5 minutes per connection. The plugin uses 80% of that and waits 3 seconds after each item: the first few are quick, a long list runs at about one item every 12 seconds. When the site refuses a search, a wider one of the same item is tried.

A price belongs to the item itself, so it stays when the item moves. Prices are saved in `config/market` and stay there, also after an update: a price is searched again only with F5 or L3, or with F9, F6 or F7 when it is older than 6 hours. **Clear all saved prices** in the Market tab starts over.

## The stash

Above the open tab stand its worth and the worth of all tabs. A tab counts once you have opened it, also after a restart; the number in brackets says how many do. **Count tabs again** in the Market tab starts over, for example in a new league.

Items in the stash are not searched by themselves. Press **Search this tab** above the open tab, or **F6**, for the open one (also a merchant or guild tab), and **Search all tabs**, or **F7**, for all of them: every item the price list does not know is searched, white and blue ones too, but no waystones. The game loads a tab only when it is opened, so after F7 open your other tabs: each joins until you close the stash. The prices are kept. Scanning again searches what is new and what is older than 6 hours. You can close the stash meanwhile; the number beside the buttons is what is left. A full tab takes a while and uses up part of the 600 searches in 6 hours. The keys and the buttons can be changed in the Market tab.

**Show every price in the stash** (off at first) also shows kinds you hid and prices under your minimum; a scan searches the hidden kinds only with it on.

## What is searched

What the price list (poe.ninja) knows is never searched: currency, runes, uncut gems, essences and more. Uniques show the poe.ninja price of their name (`~`) until you search them. Nothing is searched on the trade site by itself.

## How rares are compared

- Fire, cold and lightning resistance as one total, the base's own included.
- Extra fire, cold, lightning and chaos damage of a jewel ("Gain 12% of Damage as Extra Cold Damage") together, whatever the kinds: as many of them, about as high.
- An identified unique with others of its name, by its rolls; what its base rolled, such as the charm slots of a belt, counts too; modifiers that are the same on every copy do not, unless a corruption changed them. Each roll may be a tenth of its range worse (37 for a 38 that rolls 30 to 40); with fewer than three sellers it is compared less strictly. One without rolls has its poe.ninja price. An unidentified item is searched among unidentified ones: a unique by its name, or by its base when several uniques share the picture; other items by base, rarity and item level. A unique with modifiers still to be revealed, such as a fresh Heart of the Well, is searched among those with as many unrevealed ones. With "+" nobody sells one with such rolls: the poe.ninja price is shown. Uniques lying on the ground always have the poe.ninja price.
- Weapons by damage per second: the total, and the elemental (fire, cold and lightning together) or the physical part, whichever is larger.
- Damage added to attacks on rings, gloves and quivers: any of physical, fire, cold and lightning counts.
- Armour, evasion and energy shield by the item's totals.
- The prices of waystones, tablets, jewels, uncut gems, fragments, trial keys, currency and socket items (runes, soul cores, idols) can each be hidden in the inventory and the stash.
- Magic gear and jewels among magic ones, and normal ones among normal ones of the same base, both with at least the same item level (82 and up count as 82).
- Optional: rare and magic gear only among the same base (a Spectral Kris among Spectral Krises).
- Optional: rares only among items of at least the same item level; gear only among items with at least the same level requirement; gear only among items with at least as many rune sockets.
- Other search options count for new searches; prices found before stay until you search the item again.
- Empty prefixes and suffixes of rare and magic gear and jewels count: they are compared with items that have at least as many. When nobody sells one, the same search runs again without them, and the price gets a `*`. Not for corrupted or mirrored items.

## Build

`build.cmd` (Visual Studio with the C++ workload). Tests: `Plugins/MarketPricer/tests`.

## Credits

Built on [NinjaPricer](https://github.com/POEFixer/NinjaPricer) 1.1.2 by POEFixer. Other parts: see `THIRD_PARTY.txt`.
