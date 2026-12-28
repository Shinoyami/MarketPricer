#include <functional>
#include <map>
#include <cstring>
// Tests of the market engine, offline. Usage: tests <stats.json> <fetch answer.json> <bases.txt> <items.json>
#include "../market/Service.h"
#include "../market/Keys.h"
#include "../market/Hover.h"
#include "../market/Pad.h"
#include "../market/Tabs.h"
#include "../market/Sockets.h"
#include "../market/ModValues.h"
#include "../RunePanel.h"
#include "../ItemKind.h"
#include <cstdio>
#include <iostream>
using namespace Market;
static int g_bad = 0, g_all = 0;
#define CHECK(c) do { ++g_all; if (!(c)) { ++g_bad; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

static Stat S(const char* key, const char* text, float v0, float v1 = 0, bool imp = false) { return { key, text, v0, v1, imp }; }

int main(int argc, char** argv) try {
    setvbuf(stdout, nullptr, _IONBF, 0);
    if (argc < 5) return 2;
    const std::string stats = *ReadWhole(argv[1]);
    StatTable t;
    CHECK(!t.Load("<html>")); CHECK(!t.Load("{\"result\":[]}")); CHECK(t.Load(stats));
    BaseTable bases; { std::ifstream in(argv[3]); bases.Load(in); }
    CHECK(bases.Category("Emerald Ring") == "accessory.ring");
    CHECK(bases.Category("Runemastered Lamellar Mail") == "armour.chest");
    CHECK(bases.Category("Exalted Orb").empty());

    // Ids
    CHECK(StatHash({ "num_charm_slots" }) == 554899692u);
    CHECK(t.Find(S("base_maximum_life", "", 74))->id == "explicit.stat_3299347043");
    CHECK(t.Find(S("local_minimum_added_physical_damage", "", 5, 9))->text == "Adds # to # Physical Damage");
    CHECK(t.Find(S("local_physical_damage_+%", "120% increased Physical Damage", 120))->text.find("increased Physical Damage") != std::string::npos);
    CHECK(!t.Find(S("no_such_stat", "", 1)));

    // Text
    std::vector<double> n;
    CHECK(Template("+74 to [Life|maximum Life]", &n) == "# to maximum Life" && n.size() == 1 && n[0] == 74);
    CHECK(*StatValue(S("x", "Adds 5 to 9 Fire Damage", 5, 9)) == 7);
    CHECK(*StatValue(S("x", "10% reduced Movement Speed", -10)) == -10);
    CHECK(*StatValue(S("x", "+3.5% to Critical Hit Chance", 350)) == 3.5);
    CHECK(!StatValue(S("x", "", 5)));
    CHECK(Below(100, 10) == 90 && Below(1, 10) == 1 && Below(5, 10) == 5 && Below(3.5, 10) == 3.1);

    // The real listings: every explicit modifier the site returns is known, and its text gives its value
    const json real = json::parse(*ReadWhole(argv[2]));
    int mods = 0, byText = 0;
    for (const json& r : real["result"]) for (const json& m : r["item"]["explicitMods"]) {
        ++mods;
        Stat s; s.key = "unknown_key"; s.text = m["description"];
        const std::string want = m["hash"].get<std::string>().substr(5);
        const auto e = t.Find(s);
        if (e && e->id == want) ++byText; else std::printf("  text route: %s want %s got %s\n", s.text.c_str(), want.c_str(), e ? e->id.c_str() : "-");
    }
    std::printf("real modifiers matched by text alone: %d of %d\n", byText, mods);

    // Weapons: the site's own damage per second of real listings, from the base and the modifiers alone
    WeaponTable weapons; { std::ifstream in(std::filesystem::path(argv[3]).parent_path() / "weapons.txt"); weapons.Load(in); }
    CHECK(weapons.Find("Heavy Bow") && weapons.Find("Heavy Bow")->attackMs == 870); CHECK(!weapons.Find("Emerald Ring"));
    for (int a = 5; a < argc; ++a) {
        const json all = json::parse(*ReadWhole(argv[a]));
        int same = 0, counted = 0;
        for (const json& r : all) {
            const json& i = r["item"]; Item w; w.base = i["baseType"]; w.rarity = Rarity::Rare;
            if (!weapons.Find(w.base) || i.contains("runeMods")) continue;
            for (const json& m : i["explicitMods"]) { Stat s; s.text = StripMarkup(m["description"].get<std::string>()); std::vector<double> nr; Template(s.text, &nr); s.key = "local_?"; s.v0 = nr.empty() ? 0.f : (float)nr[0]; s.v1 = nr.size() > 1 ? (float)nr[1] : 0.f; w.stats.push_back(s); }
            SearchOptions exact; exact.percentBelow = 0; exact.skipWeak = false;
            const json f = json::parse(BuildSearch(w, bases.Category(w.base), t, exact, weapons.Find(w.base)).body)["query"]["filters"]["equipment_filters"]["filters"];
            const double mine = f["dps"]["min"], site = i["extended"]["dps"]; ++counted;
            if (std::fabs(mine - site) <= site * 0.02) ++same; else std::printf("  %s: mine %.0f site %.1f\n", w.base.c_str(), mine, site);
        }
        std::printf("weapon damage per second as on the site: %d of %d\n", same, counted); CHECK(counted > 4 && same == counted);
    }

    // Searches
    SearchOptions o;
    o.goodRare = 1; o.allMagic = true;   // the number itself is tested below
    Item ring; ring.base = "Emerald Ring"; ring.rarity = Rarity::Rare;
    ring.stats = { S("base_maximum_life", "+80 to maximum Life", 80), S("base_fire_damage_resistance_%", "+40% to Fire Resistance", 40),
                   S("base_cold_damage_resistance_%", "+30% to Cold Resistance", 30), S("base_item_found_rarity_+%", "18% increased Rarity of Items found", 18),
                   S("accuracy_rating", "+140 to Accuracy Rating", 140, 0, true) };
    Search s = BuildSearch(ring, "accessory.ring", t, o);
    CHECK(!s.weak && !s.body.empty() && s.wider.size() == 1);
    { const json q = json::parse(s.body)["query"]; const json& f = q["stats"][0]["filters"];
      CHECK(f.size() == 3); CHECK(!q.contains("type")); CHECK(q["filters"]["type_filters"]["filters"]["category"]["option"] == "accessory.ring");
      bool res = false, life = false;
      for (const json& e : f) { if (e["id"] == "pseudo.pseudo_total_elemental_resistance") res = e["value"]["min"] == 63; if (e["id"] == "pseudo.pseudo_total_life") life = e["value"]["min"] == 72; }
      CHECK(res); CHECK(life); CHECK(q["filters"]["misc_filters"]["filters"]["corrupted"]["option"] == "false"); }
    // Movement speed is never what a wider search gives up
    Item boots; boots.base = "Elaborate Sandals"; boots.rarity = Rarity::Rare;
    boots.stats = { S("base_movement_velocity_+%", "35% increased Movement Speed", 35), S("base_maximum_life", "+147 to maximum Life", 147),
                    S("base_cold_damage_resistance_%", "+45% to Cold Resistance", 45), S("local_energy_shield_+%", "63% increased Energy Shield", 63) };
    { CHECK(BuildSearch(boots, "armour.boots", t, o).wider.size() == 1);   // by itself: two searches at most
      Item own = boots; own.all = true; const Search b = BuildSearch(own, "armour.boots", t, o); CHECK(b.wider.size() == 2);
      CHECK(json::parse(b.body)["query"]["stats"].size() == 1 && json::parse(b.body)["query"]["stats"][0]["filters"].size() == 4);
      for (const auto& w : b.wider) { const json g = json::parse(w)["query"]["stats"]; CHECK(g[0]["type"] == "and" && g[0]["filters"].size() == 1 && g[0]["filters"][0]["id"] == "explicit.stat_2250533757"); CHECK(g[1]["type"] == "count"); } }
    // Armour by its totals: a weak base with the same modifiers is no match
    { Item b2 = boots; b2.defences = { 0, 0, 100 }; const json q = json::parse(BuildSearch(b2, "armour.boots", t, o).body)["query"];
      CHECK(q["filters"]["equipment_filters"]["filters"]["es"]["min"] == 176); CHECK(q["stats"][0]["filters"].size() == 3);
      CHECK(!q["filters"]["equipment_filters"]["filters"].contains("ar")); }
    // A physical weapon: the same base first, any base last
    { Item bow; bow.base = "Heavy Bow"; bow.rarity = Rarity::Rare; bow.stats = { S("local_physical_damage_+%", "150% increased Physical Damage", 150), S("local_minimum_added_physical_damage", "Adds 20 to 40 Physical Damage", 20, 40) };
      const Search b = BuildSearch(bow, "weapon.bow", t, o); CHECK(json::parse(b.body)["query"]["type"] == "Heavy Bow"); CHECK(!json::parse(b.wider.back())["query"].contains("type")); }
    // Damage added to attacks: any of the four kinds will do
    { Item g; g.base = "Ruby Ring"; g.rarity = Rarity::Rare; g.stats = { S("attack_minimum_added_fire_damage", "Adds 10 to 20 Fire damage to Attacks", 10, 20), S("attack_minimum_added_cold_damage", "Adds 20 to 40 Cold damage to Attacks", 20, 40),
          S("base_fire_damage_resistance_%", "+30% to Fire Resistance", 30), S("base_fire_damage_resistance_%", "+25% to Fire Resistance", 25, 0, true) };
      const json st = json::parse(BuildSearch(g, "accessory.ring", t, o).body)["query"]["stats"]; CHECK(st.size() == 3);
      CHECK(st[0]["filters"].size() == 1 && st[0]["filters"][0]["value"]["min"] == 49);   // the ring's own 25% counts
      CHECK(st[1]["type"] == "count" && st[1]["filters"].size() == 4 && st[1]["value"]["min"] == 1 && st[1]["filters"][0]["value"]["min"] == 27);
      CHECK(st[2]["value"]["min"] == 2 && st[2]["filters"][0]["value"]["min"] == 13); }
    // Free prefixes and suffixes, and magic gear among magic gear
    { const auto slots = [&](const std::string& body, const char* which) { const json q = json::parse(body); for (const json& e : q["query"]["stats"][0]["filters"]) if (e["id"] == std::string("pseudo.pseudo_number_of_empty_") + which + "_mods") return e["value"]["min"].get<int>(); return 0; };
      Item g = boots; CHECK(slots(BuildSearch(g, "armour.boots", t, o).body, "prefix") == 0);   // not known
      g.prefixes = 3; g.suffixes = 1; const Search b = BuildSearch(g, "armour.boots", t, o); CHECK(slots(b.body, "prefix") == 0 && slots(b.body, "suffix") == 2); CHECK(slots(b.wider.back(), "suffix") == 0);
      // Nobody sells one with them: first the very same search without them, and never again with them
      CHECK(b.freeFirst && b.wider.size() == 2); { json with = json::parse(b.body); auto& list = with["query"]["stats"][0]["filters"]; list.erase(list.size() - 1); CHECK(with == json::parse(b.wider[0])); } for (const auto& w : b.wider) CHECK(!Has(w, "empty_"));
      { Item f = g; f.suffixes = 3; const Search n = BuildSearch(f, "armour.boots", t, o); CHECK(!n.freeFirst && n.wider.size() == 1 && !Has(n.body, "empty_")); f = g; f.all = true; const Search every = BuildSearch(f, "armour.boots", t, o); CHECK(every.freeFirst && !Has(every.wider[0], "empty_")); }
      // Bases that hold more of one kind and less of the other
      { Item r = ring; r.stats.push_back({ "a", "-1 Prefix Modifier allowed", -1, 0, true }); r.stats.push_back({ "b", "+1 Suffix Modifier allowed", 1, 0, true }); r.prefixes = 2; r.suffixes = 1; const std::string one = BuildSearch(r, "accessory.ring", t, o).body; CHECK(slots(one, "prefix") == 0 && slots(one, "suffix") == 3);
        r = ring; r.stats.push_back({ "a", "-2 Prefix Modifiers allowed\n+2 Suffix Modifiers allowed", -2, 2, true }); r.prefixes = 0; r.suffixes = 4; const auto room = OpenSlots(r, "accessory.ring"); CHECK(room && room->prefixes == 1 && room->suffixes == 1); r.prefixes = 2; CHECK(!OpenSlots(r, "accessory.ring")); }
      Item c = g; c.corrupted = true; CHECK(slots(BuildSearch(c, "armour.boots", t, o).body, "suffix") == 0); c = g; c.mirrored = true; CHECK(slots(BuildSearch(c, "armour.boots", t, o).body, "suffix") == 0);
      SearchOptions no = o; no.emptySlots = false; CHECK(slots(BuildSearch(g, "armour.boots", t, no).body, "suffix") == 0);
      // Never more than the site takes without a login: 6 stats, or 3 and the added damage
      for (const bool adds : { false, true }) { Item full = ring; full.prefixes = 2; full.suffixes = 2;
          for (const auto& [k, x] : { std::pair{ "a", "+30 to Strength" }, { "b", "+30 to Dexterity" }, { "c", "+30 to Intelligence" }, { "d", "+90 to maximum Mana" }, { "e", "10% increased Attack Speed" }, { "f", "+20% to Chaos Resistance" } }) full.stats.push_back(S(k, x, 30));
          if (adds) for (const char* x : { "Adds 5 to 9 Fire damage to Attacks", "Adds 6 to 9 Cold damage to Attacks" }) full.stats.push_back(S(x, x, 5, 9));
          const Search fs = BuildSearch(full, "accessory.ring", t, o); std::vector<std::string> bodies = fs.wider; bodies.push_back(fs.body);
          for (const auto& one : bodies) { size_t count = 0; const json asked = json::parse(one); for (const json& group : asked["query"]["stats"]) count += group["filters"].size(); if (count > (adds ? 11u : 6u) || count < 4) std::printf("  size %zu adds %d: %s\n", count, adds, json::parse(one)["query"]["stats"].dump().c_str()); CHECK(count <= (adds ? 11u : 6u) && count >= 4); } }
      g.prefixes = 4; CHECK(slots(BuildSearch(g, "armour.boots", t, o).body, "suffix") == 0);
      Item m; m.base = "Emerald Ring"; m.rarity = Rarity::Magic; m.prefixes = 0; m.suffixes = 1; m.stats = { S("base_item_found_rarity_+%", "18% increased Rarity of Items found", 18) };
      const Search s1 = BuildSearch(m, "accessory.ring", t, o); CHECK(slots(s1.body, "prefix") == 1 && slots(s1.body, "suffix") == 0 && s1.freeFirst && !Has(s1.wider[0], "empty_"));   // a magic item has room for one of each
      { Item two = m; two.suffixes = 2; CHECK(!Has(BuildSearch(two, "accessory.ring", t, o).body, "empty_")); two = m; two.rarity = Rarity::Unique; CHECK(!OpenSlots(two, "accessory.ring")); }
      CHECK(json::parse(s1.body)["query"]["filters"]["type_filters"]["filters"]["rarity"]["option"] == "magic");
      const auto level = [&](const std::string& body) { const json f = json::parse(body)["query"]["filters"]["type_filters"]["filters"]; return f.contains("ilvl") ? f["ilvl"]["min"].get<int>() : 0; };
      m.byLevel = true; m.itemLevel = 79; { const Search l = BuildSearch(m, "accessory.ring", t, o); CHECK(level(l.body) == 79 && level(l.wider.back()) == 0); }
      { Item n = m; n.itemLevel = 84; CHECK(level(BuildSearch(n, "accessory.ring", t, o).body) == 82); CHECK(ItemKey(n) != ItemKey(m)); }
      { Item n = m; n.base = "Emerald"; const std::string b1 = BuildSearch(n, "jewel", t, o).body; CHECK(level(b1) == 79 && json::parse(b1)["query"]["type"] == "Emerald"); }
      CHECK(level(BuildSearch(boots, "armour.boots", t, o).body) == 0);   // a rare is worth its rolls
      m.stats = { S("base_maximum_mana", "+20 to maximum Mana", 20) }; CHECK(!BuildSearch(m, "accessory.ring", t, o).weak);   // one good modifier is enough
      { Item bad = m; bad.stats = { S("base_projectile_speed_+%", "20% increased Projectile Speed", 20) }; CHECK(BuildSearch(bad, "accessory.ring", t, o).weak); }
      { Item r = m; r.rarity = Rarity::Rare; CHECK(BuildSearch(r, "accessory.ring", t, o).weak);   // +20 mana: a low roll
        r.stats = { S("base_maximum_life", "+90 to maximum Life", 90) }; CHECK(!BuildSearch(r, "accessory.ring", t, o).weak); SearchOptions three; CHECK(three.goodRare == 2); three.goodRare = 3; CHECK( BuildSearch(r, "accessory.ring", t, three).weak);
        r.stats.push_back(S("base_item_found_rarity_+%", "25% increased Rarity of Items found", 25)); CHECK(!BuildSearch(r, "accessory.ring", t, three).weak);
        r.stats = { S("base_maximum_life", "+40 to maximum Life", 40), S("base_fire_damage_resistance_%", "+12% to Fire Resistance", 12), S("base_lightning_damage_resistance_%", "+11% to Lightning Resistance", 11), S("base_maximum_mana", "+90 to maximum Mana", 90) }; CHECK(BuildSearch(r, "accessory.ring", t, three).weak); r.all = true; CHECK(!BuildSearch(r, "accessory.ring", t, three).weak); r.all = false; r.stats = { S("base_projectile_speed_+%", "20% increased Projectile Speed", 20) }; CHECK(BuildSearch(r, "accessory.ring", t, o).weak); }
      // Two magic weapons: one good modifier is enough; without any it is skipped, or searched by its base when nothing is skipped
      { Item w; w.base = "Giant Maul"; w.rarity = Rarity::Magic; w.byLevel = true; w.itemLevel = 78; w.stats = { S("local_minimum_added_fire_damage", "Adds 72 to 127 Fire Damage", 72, 127), S("local_hit_damage_stun_multiplier_+%", "Causes 71% increased Stun Buildup", 71) };
        const Search a = BuildSearch(w, bases.Category(w.base), t, o, weapons.Find(w.base)); CHECK(!a.weak && !a.body.empty()); const json f = json::parse(a.body)["query"]["filters"]; std::printf("  maul: %s\n", a.body.c_str());
        CHECK(f["type_filters"]["filters"]["category"]["option"] == "weapon.twomace" && f["type_filters"]["filters"]["rarity"]["option"] == "magic" && f["type_filters"]["filters"]["ilvl"]["min"] == 78 && f["equipment_filters"]["filters"]["dps"]["min"].get<int>() > 200);
        w.base = "Lethal Trap"; w.stats = { S("local_attribute_requirements_+%", "35% reduced Attribute Requirements", -35) };
        CHECK(BuildSearch(w, bases.Category(w.base), t, o, weapons.Find(w.base)).weak); SearchOptions every = o; every.skipWeak = false;
        const Search b = BuildSearch(w, bases.Category(w.base), t, every, weapons.Find(w.base)); CHECK(!b.weak && b.wider.size() == 1); const json q = json::parse(b.body)["query"]; std::printf("  trap: %s\n", b.body.c_str());
        CHECK(q["type"] == "Lethal Trap" && q["filters"]["type_filters"]["filters"]["rarity"]["option"] == "magic" && level(b.body) == 78 && level(b.wider[0]) == 0 && json::parse(b.wider[0])["query"]["type"] == "Lethal Trap");
        w.rarity = Rarity::Rare; w.byLevel = false; CHECK(BuildSearch(w, bases.Category(w.base), t, o, weapons.Find(w.base)).weak); }
      Item j; j.base = "Emerald"; j.rarity = Rarity::Rare; j.prefixes = 2; j.suffixes = 1; j.stats = { S("base_item_found_rarity_+%", "18% increased Rarity of Items found", 18) };
      CHECK(slots(BuildSearch(j, "jewel", t, o).body, "suffix") == 1 && slots(BuildSearch(j, "map.tablet", t, o).body, "suffix") == 0); }
    { Item w; w.base = "Emerald Ring"; w.rarity = Rarity::Normal; w.crafting = w.byLevel = true; w.itemLevel = 81; const json q = json::parse(BuildSearch(w, "accessory.ring", t, o).body)["query"];
      CHECK(q["type"] == "Emerald Ring" && q["filters"]["type_filters"]["filters"]["rarity"]["option"] == "normal" && q["filters"]["type_filters"]["filters"]["ilvl"]["min"] == 81); }
    // A real rare has six modifiers at most: free slots never push one out of the search
    { Item r = ring; r.prefixes = 2; r.suffixes = 2; r.stats = { S("base_maximum_life", "+80 to maximum Life", 80), S("base_maximum_mana", "+90 to maximum Mana", 90), S("base_item_found_rarity_+%", "18% increased Rarity of Items found", 18), S("base_fire_damage_resistance_%", "+40% to Fire Resistance", 40) };
      const std::string one = BuildSearch(r, "accessory.ring", t, o).body; CHECK(json::parse(one)["query"]["stats"][0]["filters"].size() == 6); CHECK(Has(one, "pseudo_total_life") && Has(one, "pseudo_total_elemental_resistance") && Has(one, "empty_prefix") && Has(one, "empty_suffix")); }
    // Only among the same base, when asked to: in every search, with a price of its own
    { Item k = boots; k.base = "Spectral Kris"; k.defences = {}; Item m = k; m.rarity = Rarity::Magic; m.stats = { S("base_item_found_rarity_+%", "18% increased Rarity of Items found", 18) };
      SearchOptions x = o; const auto types = [&](const Item& i, const char* c) { const Search s = BuildSearch(i, c, t, x); std::vector<std::string> all = s.wider; all.push_back(s.body); size_t with = 0; for (const auto& one : all) if (json::parse(one)["query"].value("type", "") == i.base) ++with; return std::pair{ with, all.size() }; };
      for (Item i : { k, m }) for (const char* c : { "weapon.dagger", "armour.boots", "accessory.ring" }) { x.exactBase = false; CHECK(types(i, c).first == 0); x.exactBase = true; const auto [with, all] = types(i, c); CHECK(with == all && all >= 2); } }
    // Rune sockets: at least as many, only when asked to, and any number in the last search
    { const auto sockets = [&](const std::string& body) { const json f = json::parse(body)["query"]["filters"]; return f.contains("equipment_filters") && f["equipment_filters"]["filters"].contains("rune_sockets") ? f["equipment_filters"]["filters"]["rune_sockets"]["min"].get<int>() : 0; };
      SearchOptions x = o; Item i = boots; i.sockets = 2; CHECK(ItemKey(i) != ItemKey(boots)); CHECK(sockets(BuildSearch(i, "armour.boots", t, x).body) == 0);
      x.runeSockets = true; { const Search a = BuildSearch(i, "armour.boots", t, x); CHECK(sockets(a.body) == 2 && sockets(a.wider.back()) == 0); } CHECK(sockets(BuildSearch(boots, "armour.boots", t, x).body) == 0);
      Item w; w.base = "Spectral Kris"; w.rarity = Rarity::Normal; w.crafting = w.byLevel = true; w.itemLevel = 81; w.sockets = 1; { const Search a = BuildSearch(w, "weapon.dagger", t, x); CHECK(sockets(a.body) == 1 && a.wider.size() == 1 && sockets(a.wider[0]) == 0 && Has(a.wider[0], "ilvl")); }
      w.rarity = Rarity::Unique; w.crafting = w.byLevel = false; w.name = "Some Name"; CHECK(sockets(BuildSearch(w, "weapon.dagger", t, x).body) == 1); CHECK(BuildSearch(w, "weapon.dagger", t, o).wider.empty()); }
    // The item level of rares and the level requirement: only when asked to, and not in the last search
    { const auto part = [&](const std::string& body, const char* group, const char* id, const char* end) { const json f = json::parse(body)["query"]["filters"]; return f.contains(group) && f[group]["filters"].contains(id) ? f[group]["filters"][id].value(end, 0) : 0; };
      const auto level = [&](const std::string& b) { return part(b, "type_filters", "ilvl", "min"); }; const auto needs = [&](const std::string& b) { return part(b, "req_filters", "lvl", "min"); };
      Item i = boots; i.itemLevel = 78; i.requiredLevel = 65; { const Search a = BuildSearch(i, "armour.boots", t, o); CHECK(level(a.body) == 0 && needs(a.body) == 0); }
      SearchOptions x = o; x.rareLevel = true; { const Search a = BuildSearch(i, "armour.boots", t, x); CHECK(level(a.body) == 78 && needs(a.body) == 0 && level(a.wider.back()) == 0); }
      i.itemLevel = 85; CHECK(level(BuildSearch(i, "armour.boots", t, x).body) == 82);
      x = o; x.requirement = true; { const Search a = BuildSearch(i, "armour.boots", t, x); CHECK(!json::parse(a.body)["query"]["filters"]["req_filters"]["filters"]["lvl"].contains("max")); CHECK(needs(a.body) == 65 && level(a.body) == 0 && needs(a.wider.back()) == 0); }
      i.rarity = Rarity::Magic; CHECK(needs(BuildSearch(i, "armour.boots", t, x).body) == 65); i.requiredLevel = 0; CHECK(needs(BuildSearch(i, "armour.boots", t, x).body) == 0);
      x.rareLevel = true; Item tab; tab.base = "Breach Tablet"; tab.rarity = Rarity::Rare; tab.itemLevel = 80; tab.requiredLevel = 60; tab.stats = { S("base_item_found_rarity_+%", "18% increased Rarity of Items found", 18) }; { const Search a = BuildSearch(tab, "map.tablet", t, x); CHECK(level(a.body) == 0 && needs(a.body) == 0); }
      tab.base = "Emerald"; { const Search a = BuildSearch(tab, "jewel", t, x); CHECK(level(a.body) == 80 && needs(a.body) == 60); } }
    // Kinds of items, by the game's paths; without one by the price list's category
    { for (const auto& [path, kind] : std::initializer_list<std::pair<const char*, ItemKind>>{ { "Metadata/Items/Maps/MapKeyTier15", ItemKind::Waystone }, { "Metadata/Items/TowerAugment/BreachAugment", ItemKind::Tablet }, { "Metadata/Items/Jewels/JewelStr", ItemKind::Jewel }, { "Metadata/Items/Currency/CurrencyModValues", ItemKind::Currency },
          { "Metadata/Items/Currency/OmenOnAnnulRemoveAbyssMod", ItemKind::Currency }, { "Metadata/Items/SoulCores/RuneFire", ItemKind::Socket }, { "Metadata/Items/Expedition/Expedition2Logbook", ItemKind::Other }, { "Metadata/Items/MapFragments/CurrencyBreachFragment", ItemKind::Fragment },
          { "Metadata/Items/Currency/Abyss/AbyssPinnacleKey", ItemKind::Fragment }, { "Metadata/Items/Currency/Conquerors/KaruiKey", ItemKind::Fragment }, { "Metadata/Items/Pinnacle/BurningMonolithKey1", ItemKind::Fragment }, { "Metadata/Items/Ultimatum/TrialmasterKey1", ItemKind::Fragment },
          { "Metadata/Items/Currency/CurrencyExpeditionShard", ItemKind::Currency }, { "Metadata/Items/Gems/SkillGemUncut10", ItemKind::UncutGem },
          { "Metadata/Items/Sanctum/SanctumKey", ItemKind::TrialKey }, { "Metadata/Items/Ultimatum/UltimatumKeyNew", ItemKind::TrialKey }, { "Metadata/Items/UltimatumKey", ItemKind::TrialKey }, { "Metadata/Items/Sanctum/SanctumGoldKey", ItemKind::Other }, { "Metadata/Items/Gems/SkillGemFireball", ItemKind::Other },
          { "Metadata/Items/Weapons/OneHandWeapons/Daggers/FourDagger1", ItemKind::Other }, { "metadata/items/soulcores/runefire", ItemKind::Socket } }) CHECK(KindOfItem(path, "currency") == kind);
      CHECK(KindOfItem("", "runes") == ItemKind::Socket && KindOfItem("", "uncutgems") == ItemKind::UncutGem && KindOfItem("", "fragments") == ItemKind::Fragment && KindOfItem("", "jewel") == ItemKind::Jewel && KindOfItem("", "currency") == ItemKind::Currency && KindOfItem("", "armour") == ItemKind::Other && KindOfItem("", "") == ItemKind::Other); }
    // The Runeshape panel, in made-up trees of both interfaces
    { struct Node { uintptr_t up = 0; std::vector<uintptr_t> down; std::string text; bool shown = true; float w = 300, h = 30; };
      std::vector<Node> n; const auto add = [&](uintptr_t up, std::string text = {}, float w = 300, float h = 30) { n.push_back({ up, {}, std::move(text), true, w, h }); const uintptr_t e = n.size() - 1; if (up) n[up].down.push_back(e); return e; };
      const RunePanel::Ui ui{ [&](uintptr_t e) { return n[e].down; }, [&](uintptr_t e) { return n[e].up; }, [&](uintptr_t e) { return n[e].text; }, [&](uintptr_t e) { return n[e].shown; }, [&](uintptr_t e, float& w, float& h) { w = n[e].w; h = n[e].h; return true; } };
      const RunePanel::Texts texts{ { "Runeshape Combinations" }, { "{0}x {1}" } };
      const auto search = [&](std::vector<uintptr_t> roots, bool untitled = false) { RunePanel::Search f; f.Start(std::move(roots), texts, untitled); for (int i = 0; f.Active() && i < 1000; ++i) { int left = 1000; f.Step(ui, [&] { return left-- > 0; }); } CHECK(!f.Active()); return f; };
      using Found = RunePanel::Search::State;
      struct Made { uintptr_t window = 0, list = 0, row = 0; };
      // shape 0: symbols and label right in the row; 1: each in a holder, larger symbols; 2, 3: all in one holder of the row
      const auto panel = [&](uintptr_t up, int shape, bool titled = true) { Made m; m.window = add(up, "", 900, 900); const uintptr_t head = add(m.window); if (titled) add(head, "Runeshape Combinations"); add(head, "", 40, 40); add(head, "Search unlocked Recipes");
          const uintptr_t body = add(m.window), pool = add(body); for (const char* t2 : { "2x Bonus Orb", "Bonus Reward" }) add(add(pool), t2); m.list = add(add(body));
          for (int i = 0; i < 300; ++i) { const uintptr_t row = add(m.list); if (!i) m.row = row; const uintptr_t in = shape >= 2 ? add(row) : row, icons = shape == 1 ? add(in) : in; for (int k = 0; k < 3; ++k) add(icons, "", shape % 3 ? 96.f : 50.f, shape % 3 ? 96.f : 50.f); add(shape == 1 ? add(in) : in, i == 1 ? "Unique Belt" : std::to_string(i % 9 + 1) + "x Orb of Augmentation"); }
          return m; };
      const auto crowd = [&](uintptr_t up, int count) { for (int i = 0; i < count; ++i) { const uintptr_t box = add(up); for (int k = 0; k < 9; ++k) add(box, k == 3 ? "some text" : "", 50, 50); } };
      const auto fresh = [&] { n.assign(1, {}); return add(0); };
      { const uintptr_t root = fresh(); crowd(add(root), 300); const Made m = panel(root, 0); const auto f = search({ root }); CHECK(f.Now() == Found::Found && f.Found().list == m.list); CHECK(f.Found().gates == std::vector<uintptr_t>{ m.window });
        CHECK(RunePanel::Symbols(ui, m.row) == 3 && ui.text(RunePanel::Label(ui, m.row, texts)) == "1x Orb of Augmentation");
        n[m.window].shown = false; CHECK(search({ root }).Now() == Found::NotFound); CHECK(search({ root }, true).Now() == Found::NotFound); }   // closed
      for (int shape = 0; shape < 4; ++shape) for (const bool before : { true, false }) {   // deep in one crowded layer
        const uintptr_t root = fresh(), layer = add(root); if (before) crowd(layer, 2500); const uintptr_t panels = add(add(layer)); const Made m = panel(panels, shape); if (!before) crowd(layer, 2500); crowd(panels, 20);
        const auto f = search({ root }); CHECK(f.Now() == Found::Found && f.Found().window == m.window); const uintptr_t list = f.Found().list;
        CHECK(list == m.list); CHECK(f.Found().gates.size() == 4 && f.Found().gates.back() == layer);
        CHECK(RunePanel::Symbols(ui, m.row) == 3 && ui.text(RunePanel::Label(ui, m.row, texts)) == "1x Orb of Augmentation"); }
      { const uintptr_t root = fresh(), win = add(root); add(win, "Runeshape Combinations"); const uintptr_t list = add(add(win)), row = add(list); for (int k = 0; k < 4; ++k) add(row, "", 50, 50); add(row, "3x Exalted Orb"); CHECK(search({ root }).Found().list == list); }   // a single recipe
      { const uintptr_t mouse = fresh(); crowd(mouse, 50); const uintptr_t pad = add(0), layer = add(pad); const Made m = panel(layer, 1); CHECK(search({ mouse }).Now() == Found::NotFound); const auto f = search({ 0, mouse, mouse, pad }); CHECK(f.Now() == Found::Found && f.Found().list == m.list); }   // the other tree
      { const uintptr_t root = fresh(); const Made m = panel(add(root), 1, false); CHECK(search({ root }).Now() == Found::NotFound); const auto f = search({ root }, true); CHECK(f.Now() == Found::Found && f.Found().list == m.list); }   // another title
      { const uintptr_t root = fresh(); const uintptr_t w2 = add(root); add(w2, "Runeshape Combinations"); add(w2, "3x Orb of Augmentation"); const auto f = search({ root }, true); CHECK(f.Now() == Found::NotFound && f.Title()); } }   // no recipes yet
    // Rune sockets read from an item: only when everything checks out
    { std::map<uintptr_t, std::vector<uint8_t>> memory;
      const auto put = [&](uintptr_t at, size_t offset, auto value) { auto& m = memory[at]; if (m.size() < offset + sizeof(value)) m.resize(offset + sizeof(value)); std::memcpy(m.data() + offset, &value, sizeof(value)); };
      const auto read = [&](uintptr_t at, void* to, size_t size) { auto it = memory.upper_bound(at); if (it == memory.begin()) return false; --it; const size_t o2 = at - it->first; if (o2 + size > it->second.size()) return false; std::memcpy(to, it->second.data() + o2, size); return true; };
      constexpr uintptr_t it = 0x100000, det = 0x200000, look = 0x300000, list = 0x400000, named = 0x500000, n0 = 0x600000, n1 = 0x610000, comp = 0x700000, bytes = 0x800000;
      const auto build = [&](int kinds, int count) { memory.clear(); put(it, 0x08, uint64_t{ det }); put(it, 0x10, uint64_t{ list }); put(it, 0x18, uint64_t{ list + 16 }); put(it, 0x20, uint64_t{ list + 16 }); put(det, 0x28, uint64_t{ look });
          put(look, 0x28, uint64_t{ named }); put(look, 0x30, uint64_t{ named + 32 }); put(look, 0x38, uint64_t{ named + 32 }); put(named, 0, uint64_t{ n0 }); put(named, 8, int32_t{ 0 }); put(named, 12, 0); put(named, 16, uint64_t{ n1 }); put(named, 24, int32_t{ 1 }); put(named, 28, 0);
          put(n0, 0, std::array<char, 8>{ 'M', 'o', 'd', 's' }); put(n1, 0, std::array<char, 8>{ 'S', 'o', 'c', 'k', 'e', 't', 's' }); put(list, 0, uint64_t{ 0x900000 }); put(list, 8, uint64_t{ comp });
          put(comp, 0x74, int32_t{ 0 }); put(comp, 0x08, uint64_t{ it }); for (int k = 0; k < kinds; ++k) put(comp, 0x18 + 4 * k, int32_t{ 1 }); if (count) { put(comp, 0x60, uint64_t{ bytes }); put(comp, 0x68, uint64_t{ bytes + count }); put(comp, 0x70, uint64_t{ bytes + 8 }); } };
      for (int k = 0; k <= 6; ++k) { build(k, k); CHECK(RuneSockets(it, read) == k); }
      build(2, 1); CHECK(!RuneSockets(it, read)); build(0, 2); CHECK(!RuneSockets(it, read));
      build(2, 2); put(comp, 0x08, uint64_t{ det }); CHECK(!RuneSockets(it, read)); build(2, 2); put(comp, 0x18, int32_t{ 99999 }); CHECK(!RuneSockets(it, read));
      build(2, 2); put(named, 24, int32_t{ 7 }); CHECK(!RuneSockets(it, read)); build(2, 2); put(n1, 0, 'X'); CHECK(RuneSockets(it, read) == 0);
      for (const uintptr_t gone : { it, det, look, list, named, n1, comp }) { build(2, 2); memory.erase(gone); CHECK(!RuneSockets(it, read)); } CHECK(!RuneSockets(0, read)); }
    { TypeTable ty; CHECK(!ty.Load("{}")); CHECK(ty.Load(*ReadWhole(argv[4]))); Item i; i.base = "Exalted Orb"; CHECK(ty.Knows(i)); i.base = "Fireball"; CHECK(!ty.Knows(i)); i.base = "Quest Thing"; CHECK(!ty.Knows(i));
      i.rarity = Rarity::Unique; i.name = "Headhunter"; CHECK(ty.Knows(i)); }
    Item junk; junk.base = "Emerald Ring"; junk.rarity = Rarity::Rare; junk.stats = { S("base_maximum_mana", "+90 to maximum Mana", 90) };
    CHECK(!BuildSearch(junk, "accessory.ring", t, o).weak);   // one good modifier is enough
    junk.stats = { S("base_projectile_speed_+%", "20% increased Projectile Speed", 20) };
    CHECK(BuildSearch(junk, "accessory.ring", t, o).weak);
    o.skipWeak = false; CHECK(!BuildSearch(junk, "accessory.ring", t, o).weak); o.skipWeak = true;
    { Item every = junk; every.all = true; CHECK(!BuildSearch(every, "accessory.ring", t, o).weak); CHECK(ItemKey(every) == ItemKey(junk));   // "price everything in the stash"
      every.stats.clear(); const Search bare = BuildSearch(every, "accessory.ring", t, o); CHECK(!bare.weak && json::parse(bare.body)["query"]["type"] == every.base); every.all = false; CHECK(BuildSearch(every, "accessory.ring", t, o).weak); }
    Item uniq; uniq.base = "Heavy Belt"; uniq.name = "Headhunter"; uniq.rarity = Rarity::Unique;
    { const json q = json::parse(BuildSearch(uniq, "accessory.belt", t, o).body)["query"]; CHECK(q["name"] == "Headhunter" && q["type"] == "Heavy Belt"); }
    Item broken = ring; broken.base = "bad \xff byte";
    CHECK(!BuildSearch(broken, "jewel", t, o).body.empty());

    // Keys: the place never matters, the content always does
    Item same = ring; std::reverse(same.stats.begin(), same.stats.end());
    CHECK(ItemKey(ring) == ItemKey(same)); same.stats[0].v0 += 1; CHECK(ItemKey(ring) != ItemKey(same));
    same = ring; same.corrupted = true; CHECK(ItemKey(ring) != ItemKey(same));
    same = ring; same.itemLevel = 80; CHECK(ItemKey(ring) != ItemKey(same));   // the item level may count
   

    // Prices
    const std::map<std::string, double> rate{ { "chaos", 1 }, { "exalted", 0.5 }, { "divine", 100 } };
    CHECK(!EstimatePrice({}, rate)); CHECK(!EstimatePrice({ { 5, "mystery", "a" } }, rate));
    { std::vector<Listing> l{ { 1, "exalted", "bait" } }; for (int i = 0; i < 9; ++i) l.push_back({ 1.0 + i * 0.05, "divine", "s" + std::to_string(i) });
      const auto e = EstimatePrice(l, rate); CHECK(e && e->chaos >= 100 && e->chaos <= 115 && e->sure && e->sellers == 9); }
    { const auto e = EstimatePrice({ { 3, "divine", "a" }, { 2, "divine", "a" } }, rate); CHECK(e && e->sellers == 1 && e->chaos == 200 && !e->sure); }

    // Limits
    { Limiter l({ { 5, 10 }, { 15, 60 }, { 30, 300 }, { 600, 21600 } }, 80);
      int64_t now = 1000000; std::vector<int64_t> sent;
      while (now < 1000000 + 7 * 3600) { const int64_t w = l.WaitSeconds(now); if (w > 0) { now += w; continue; } l.Sent(now); sent.push_back(now); now += 2; }
      bool good = true;
      for (const auto& r : std::vector<std::pair<int, int>>{ { 5, 10 }, { 15, 60 }, { 30, 300 }, { 600, 21600 } })
          for (size_t i = 0; i < sent.size(); ++i) { size_t c = 0; for (size_t k = i; k < sent.size() && sent[k] <= sent[i] + r.second; ++k) ++c; good = good && static_cast<int>(c) < r.first; }
      CHECK(good); std::printf("never over a limit in 7 h, %zu searches; first hour %zu\n", sent.size(), static_cast<size_t>(std::count_if(sent.begin(), sent.end(), [](auto x) { return x < 1000000 + 3600; })));
      Limiter again({ { 5, 10 } }); again.Load(l.Save(), now); CHECK(again.WaitSeconds(now) >= 0);
      Limiter other({ { 5, 10 } }, 100); other.Update("5:10:60", "5:10:0", now); CHECK(other.WaitSeconds(now) > 0);
      other.Update("5:10:60", "6:10:60", now); CHECK(other.WaitSeconds(now) >= 60); }

    // Magic gear: both modifiers good, unless all of it is wanted
    { SearchOptions two; Item b; b.base = "Gold Ring"; b.rarity = Rarity::Magic; b.byLevel = true; b.itemLevel = 80; const auto weak = [&] { return BuildSearch(b, "accessory.ring", t, two).weak; };
      const Stat rarity = S("base_item_found_rarity_+%", "25% increased Rarity of Items found", 25), life = S("base_maximum_life", "+90 to maximum Life", 90), low = S("base_maximum_life", "+20 to maximum Life", 20);
      b.stats = { rarity }; CHECK(weak()); b.stats = { rarity, low }; CHECK(weak()); b.stats = { rarity, life }; CHECK(!weak()); two.skipWeak = false; CHECK(!weak()); b.stats = { rarity }; CHECK(weak());
      two.allMagic = true; CHECK(!weak()); two.allMagic = false; b.all = true; CHECK(!weak()); }

    // Tablets: one modifier is enough, whatever the rarity and the numbers for gear
    { SearchOptions strict; strict.goodRare = 6; Item b; b.base = "Breach Tablet"; b.itemLevel = 80;
      for (const Rarity r : { Rarity::Magic, Rarity::Rare }) { b.rarity = r; b.stats = { S("base_item_found_rarity_+%", "18% increased Rarity of Items found", 18) }; CHECK(!BuildSearch(b, "map.tablet", t, strict).weak); b.stats.clear(); CHECK(BuildSearch(b, "map.tablet", t, strict).weak); }
      b.rarity = Rarity::Unique; b.name = "X"; CHECK(!BuildSearch(b, "map.tablet", t, strict).weak); }

    // Rares: enough good modifiers, and not their low rolls
    { CHECK(GoodModifier("# to maximum Life", 2, 59) == 0 && GoodModifier("# to maximum Life", 2, 60) == 1 && GoodModifier("#% to Fire Resistance", 2, 24) == 0 && GoodModifier("#% to Chaos Resistance", 2, 13) == 1);
      CHECK(GoodModifier("#% to all Elemental Resistances", 2, 11) == 1 && GoodModifier("#% increased Movement Speed", 4, 10) == 2 && GoodModifier("Thorns", 0, 90) == 0 && GoodModifier("#% increased Attack Speed", 3, 5) == 1);
      CHECK(IsRune("Iron Rune") && IsRune("Farrul's Rune of the Chase") && IsRune("Rune of X") && !IsRune("Runic Alloy") && !IsRune("Runeforged Ring") && !IsRune("Idol of Rune") == false && !IsRune("Serpent Idol") && !IsRune("Soul Core of Tacati"));
      Price p; p.state = State::Priced; p.time = 1000; for (const float c : { 0.07f, 5.0f }) { p.chaos = c; CHECK(!Cache::Stale(p, 999 + 6 * 3600, 6) && Cache::Stale(p, 1000 + 6 * 3600, 6) && !Cache::Stale(p, 1000 + 9000 * 3600, 0)); } CHECK(Settings{}.hours == 0); }

    // The limit over hours: slower once the share is used, never over it, and the site's own count is what counts
    { const std::string rules = "5:10:60,15:60:300,30:300:1800,600:21600:3600"; int64_t now = 9000000;
      Limiter l({ { 5, 10 } }, 80); l.Update(rules, "1:10:0,1:60:0,1:300:0,470:21600:0", now); CHECK(l.WaitSeconds(now) == 0 && !l.OfHours(now).slow && l.OfHours(now).used == 470);
      now += 1000; for (int i = 0; i < 12; ++i) { l.Sent(now); now += 40; }
      CHECK(l.OfHours(now).slow && l.OfHours(now).max == 600 && l.OfHours(now).hours == 6); const auto w = l.WaitSeconds(now); CHECK(w > 0 && w <= 120);   // not hours
      l.SetShare(100); CHECK(l.WaitSeconds(now) == 0); l.SetShare(80);   // the player's own
      l.Sent(now); l.Update(rules, "1:10:0,1:60:0,8:300:0,200:21600:0", now); CHECK(l.OfHours(now).used == 200 && !l.OfHours(now).slow && l.WaitSeconds(now) == 0);
      Limiter f({ { 5, 10 } }, 80); f.Update(rules, "1:10:0,1:60:0,1:300:0,470:21600:0", now); std::vector<int64_t> at; const int64_t end = now + 21000; int64_t longest = 0;
      while (now < end) { const int64_t wait = f.WaitSeconds(now); longest = (std::max)(longest, wait); if (wait) { now += wait; continue; } f.Sent(now); at.push_back(now); now += 2; }
      CHECK(at.size() + 470 < 596 && at.size() > 110 && longest <= 600); f.SetShare(100); CHECK(f.WaitSeconds(now) == 0); f.SetShare(80); std::printf("470 used: %zu more in 6 h, longest pause %lld s\n", at.size(), static_cast<long long>(longest)); }

    {   // extra damage of a jewel is asked for by its sum; Heart of the Well by its modifiers
        const auto heart = [&](double cold, double lightning) { Item h; h.base = "Diamond"; h.name = "Heart of the Well"; h.rarity = Rarity::Unique; h.stats = { Stat{ "non_skill_base_all_damage_%_to_gain_as_cold", "Gain " + std::to_string(int(cold)) + "% of Damage as Extra Cold Damage", float(cold) }, Stat{ "non_skill_base_all_damage_%_to_gain_as_lightning", "Gain " + std::to_string(int(lightning)) + "% of Damage as Extra Lightning Damage", float(lightning) },
            S("critical_strike_chance_+%", "12% increased Critical Hit Chance", 12), S("base_stun_threshold_reduction_+%", "20% increased Stun Buildup", 20) }; return h; };
        const auto sum = [](const std::string& body) { const json q = json::parse(body)["query"]; CHECK(body.find("weight") == std::string::npos); for (const json& g : q["stats"]) if (g["type"] == "count" && g["filters"].size() == 4) return g; return json(); };   // the highest first
        SearchOptions x = o; x.percentBelow = 10;
        const Search a = BuildSearch(heart(18, 15), "jewel", t, x); const json q = json::parse(a.body)["query"]; const json g = sum(a.body);
        std::printf("  heart: %s\n", q.dump().c_str());
        CHECK(!a.weak && q["name"] == "Heart of the Well" && q["type"] == "Diamond" && g["filters"].size() == 4 && g["value"]["min"] == 1 && q["stats"].size() == 3 && q["stats"][2]["value"]["min"] == 2);
        for (const json& f : q["stats"][2]["filters"]) CHECK(f["value"]["min"] == 14);
        for (const json& f : g["filters"]) CHECK(f["value"]["min"] == 16 && f["id"].get<std::string>().starts_with("explicit.stat_"));
        CHECK(q["stats"][0]["filters"].size() == 1);   // critical hits, not stun, and no single kind of damage
        CHECK(!a.wider.empty() && sum(a.wider.back())["filters"][0]["value"]["min"] == 14 && json::parse(a.wider.back())["query"]["stats"].size() >= 2);
        { Item h = heart(14, 12); h.stats[2] = S("base_maximum_fire_damage_resistance_%", "+1% to Maximum Fire Resistance", 1); h.stats[3] = S("gain_x_rage_when_hit", "Gain 1 Rage when Hit by an Enemy", 1); const Search b = BuildSearch(h, "jewel", t, x); std::printf("  live: %s\n", b.body.c_str()); for (const auto& more : b.wider) std::printf("  wide: %s\n", more.c_str()); }
        const json last = json::parse(a.wider.back())["query"]; CHECK(last["name"] == "Heart of the Well");
        CHECK(ItemKey(heart(18, 15)) != ItemKey(heart(9, 9)) && ItemKey(heart(9, 9)) == ItemKey(heart(9, 9)));
        Item plain = heart(9, 9); plain.stats.clear(); CHECK(sum(BuildSearch(plain, "jewel", t, x).body).is_null());
        Item low = heart(9, 9); low.stats = { low.stats[3] }; { const Search b = BuildSearch(low, "jewel", t, x); CHECK(!b.weak && json::parse(b.body)["query"]["name"] == "Heart of the Well"); }
        Item same = heart(9, 9), more = heart(18, 15); for (Item* i : { &same, &more }) for (Stat& s : i->stats) s.fixed = true; CHECK(sum(BuildSearch(same, "jewel", t, x).body).is_null() && ItemKey(same) == ItemKey(more) && !HasRolls(same));
        {   // the bound follows how far a modifier can roll, not how large it is
            CHECK(RollBound(38, 10, 10, false) == 37 && RollBound(236, 100, 10, false) == 226 && RollBound(3, 2, 10, false) == 3 && RollBound(-6, 20, 10, true) == -4 && RollBound(1.5, 1, 10, false) == 1.4);
            CHECK(LessIsMore("#% increased Charm Charges used") && !LessIsMore("#% reduced Charm Charges used") && LessIsMore("# Physical Damage taken from Attack Hits") && !LessIsMore("#% of Damage taken Recouped as Life") && !LessIsMore("#% increased Mana Cost Efficiency"));
            Item b; b.base = "Utility Belt"; b.name = "Ingenuity"; b.rarity = Rarity::Unique; b.listed = true;
            b.stats = { S("charm_charges_gained_+%", "15% reduced Charm Charges gained", -15), S("charm_charges_used_+%", "6% reduced Charm Charges used", -6), S("no_key_1", "27% increased bonuses gained from left Equipped Ring", 27) };
            b.stats[0].width = 40; b.stats[1].width = 20; b.stats[2].width = 10;
            const Search s = BuildSearch(b, "accessory.belt", t, x); const json f = json::parse(s.body)["query"]["stats"][0]["filters"]; std::printf("  ingenuity: %s\n", f.dump().c_str());
            const auto value = [&](const char* text) { const std::string id = t.IdOf("explicit", text); for (const json& e : f) if (e["id"] == id) return e["value"]; return json(); };
            CHECK(f.size() == 3 && value("#% increased Charm Charges gained")["min"] == -19 && value("#% reduced Charm Charges used")["min"] == 4 && value("#% increased bonuses gained from left Equipped Ring")["min"] == 26 && s.wider.size() == 2);
            const CheckForm cf = MakeForm(b, "accessory.belt", t, nullptr, 10); for (const CheckRow& r : cf.rows) if (Has(r.text, "Charges used")) CHECK(r.on && r.min == 4 && !r.max);
            CHECK(RollValue(S("k", "4% increased Charm Charges used", 4), "#% reduced Charm Charges used") == -4 && RollValue(S("k", "30% reduced Shock Duration on you", 30), "#% increased Shock Duration on you") == -30 && RollValue(S("k", "+20 to maximum Life", 20), "# to maximum Life") == 20);
            Item d; d.base = "Time-Lost Diamond"; d.name = "Against the Darkness"; d.rarity = Rarity::Unique; d.listed = true; d.stats = { S("base_maximum_life", "+8 to maximum Life", 8), S("base_cold_damage_resistance_%", "+2% to Cold Resistance", 2) }; d.stats[0].width = 0; d.stats[1].width = 2;
            const std::string db = BuildSearch(d, "jewel", t, x).body; CHECK(db.find("explicit.stat_1316656343") != std::string::npos && db.find("explicit.stat_2884937919") != std::string::npos);
            Item cl; cl.base = "Mail Belt"; cl.name = "Coward's Legacy"; cl.rarity = Rarity::Unique; cl.listed = cl.corrupted = true;
            cl.stats = { S("flask_charges_used_+%", "10% reduced Flask Charges used", -10, 0, true), S("local_charm_slots", "Has 2 Charm Slots", 2, 0, true), S("base_movement_velocity_+%", "6% increased Movement Speed", 6), S("additional_strength", "-15 to Strength", -15), S("additional_dexterity", "+21 to Dexterity", 21) };
            cl.stats[0].width = 5; cl.stats[1].width = 2; cl.stats[2].width = 5; cl.stats[3].width = 10; cl.stats[4].width = 10;
            { const Search c = BuildSearch(cl, "accessory.belt", t, x); const json cq = json::parse(c.body)["query"]["stats"][0]["filters"]; std::printf("  coward: %s\n", cq.dump().c_str()); CHECK(cq.size() == 5 && cq.dump().find("{\"id\":\"implicit.stat_1416292992\",\"value\":{\"min\":2.0}}") != std::string::npos && cq.dump().find("implicit.stat_644456512") != std::string::npos);
              for (const std::string& wide : c.wider) CHECK(json::parse(wide)["query"]["stats"][0]["filters"].dump().find("implicit.stat_1416292992") != std::string::npos);
              Item three = cl; three.stats[1].v0 = 3; CHECK(ItemKey(three) != ItemKey(cl));
              const CheckForm form = MakeForm(cl, "accessory.belt", t, nullptr, 10); int on = 0; for (const CheckRow& r : form.rows) on += r.on && r.kind == CheckRow::Implicit; CHECK(on == 2); }
            Item fl; fl.base = "Ultimate Life Flask"; fl.name = "Blood of the Warrior"; fl.rarity = Rarity::Unique; fl.listed = true; fl.stats = { S("base_maximum_life", "+30 to maximum Life", 30) }; CHECK(json::parse(BuildSearch(fl, "flask.life", t, x).body)["query"]["stats"][0]["filters"].size() == 1);
        }
        // any unique by its rolls; what all copies have alike is not asked for
        Item hh; hh.base = "Heavy Belt"; hh.name = "Headhunter"; hh.rarity = Rarity::Unique; hh.listed = true; hh.stats = { S("additional_strength", "+50 to Strength", 50), S("base_maximum_life", "+60 to maximum Life", 60), S("base_fire_damage_resistance_%", "+30% to Fire Resistance", 30), S("base_cold_damage_resistance_%", "+20% to Cold Resistance", 20) }; hh.stats[3].fixed = true;
        const Search hs = BuildSearch(hh, "accessory.belt", t, x); const json hq = json::parse(hs.body)["query"]; std::printf("  headhunter: %s\n", hq.dump().c_str());
        CHECK(!hs.weak && hq["name"] == "Headhunter" && hq["type"] == "Heavy Belt" && hq["stats"].size() == 1 && hq["stats"][0]["filters"].size() == 3 && hq["stats"][0]["filters"].dump().find("pseudo") == std::string::npos && !hs.wider.empty());
        { Item b = hh; b.stats[1].v0 = 40; CHECK(ItemKey(b) != ItemKey(hh)); b = hh; b.stats[3].v0 = 10; CHECK(ItemKey(b) == ItemKey(hh)); b = hh; b.stats = { S("no_such_stat", "nothing", 5) }; CHECK(BuildSearch(b, "accessory.belt", t, x).weak); b.listed = false; CHECK(!BuildSearch(b, "accessory.belt", t, x).weak); }
        { Item bow; bow.base = "Crude Bow"; bow.name = "Widowhail"; bow.rarity = Rarity::Unique; bow.stats = { S("local_physical_damage_+%", "100% increased Physical Damage", 100) }; const Weapon wb{ 10, 20, 1000 }; const json bq = json::parse(BuildSearch(bow, "weapon.bow", t, x, &wb).body)["query"]; CHECK(bq["stats"][0]["filters"].size() == 1 && bq["stats"][0]["filters"][0]["value"]["min"] == 90 && !bq["filters"].contains("equipment_filters")); }
        Item rare = heart(9, 9); rare.name = "Doom Gem"; rare.base = "Ruby"; rare.rarity = Rarity::Rare; CHECK(sum(BuildSearch(rare, "jewel", t, x).body)["filters"][0]["value"]["min"] == 8);
        rare.base = "Ruby Ring"; CHECK(sum(BuildSearch(rare, "accessory.ring", t, x).body).is_null());   // jewels only
        CheckForm f = MakeForm(heart(18, 15), "jewel", t, nullptr, 10); const auto row = [&](std::string_view text) -> CheckRow* { for (CheckRow& r : f.rows) if (Has(r.text, text)) return &r; return nullptr; };
        CHECK(row("Total extra") && row("Total extra")->on && row("Total extra")->value == 33 && row("Total extra")->min == 29 && !row("Extra Cold")->on && row("Critical")->on && !row("Stun")->on);
        json c = json::parse(ComposeCheck(f, "any"))["query"]; CHECK(c["stats"].size() == 3 && c["stats"][1]["value"]["min"] == 2 && c["stats"][1]["filters"][0]["value"]["min"] == 13 && c["stats"][2]["value"]["min"] == 1 && c["stats"][2]["filters"][0]["value"]["min"] == 16 && c["stats"][0]["filters"].size() == 1 && c["name"] == "Heart of the Well");
        Tick(f, Pick::Exact, 10); CHECK(!row("Total extra")->on && row("Extra Cold")->on && row("Extra Cold")->min == 18);
    }

    // The price check window: rows, ticks and the search made of them
    {
        CHECK(ReadTime("1970-01-02T00:00:01Z") == 86401); CHECK(ReadTime("2026-12-25T10:20:30Z") == 1798194030); CHECK(ReadTime("soon") == 0);
        Item r; r.base = "Sapphire Ring"; r.rarity = Rarity::Rare; r.itemLevel = 84; r.requiredLevel = 60;
        r.stats = { { "base_cold_damage_resistance_%", "+20% to Cold Resistance", 20, 0, true }, { "base_maximum_life", "+110 to maximum Life", 110, 0 }, { "base_item_found_rarity_+%", "25% increased Rarity of Items found", 25, 0 },
                    { "base_item_found_rarity_+%", "15% increased Rarity of Items found", 15, 0 }, { "base_fire_damage_resistance_%", "+40% to Fire Resistance", 40, 0 }, { "no_such_stat", "", 1, 0 } };
        CheckForm f = MakeForm(r, "accessory.ring", t, nullptr, 10);
        const auto row = [&](std::string_view text) -> CheckRow* { for (CheckRow& x : f.rows) if (Has(x.text, text)) return &x; return nullptr; };
        CHECK(f.canWiden && !f.sameBase && f.noCorrupted);
        CHECK(row("Rarity of Items") && row("Rarity of Items")->value == 40 && row("Rarity of Items")->on && row("Rarity of Items")->min == 36);   // two of a kind are one
        CHECK(row("Total elemental") && row("Total elemental")->value == 60 && row("Total elemental")->on && row("Total maximum life")->on);
        CHECK(!row("to Fire Resistance")->on && !row("to maximum Life")->on && !row("to Cold Resistance")->on && row("to Cold Resistance")->kind == CheckRow::Implicit);
        json q = json::parse(ComposeCheck(f, "online"))["query"];
        CHECK(q["status"]["option"] == "online" && !q.contains("type") && q["filters"]["type_filters"]["filters"]["category"]["option"] == "accessory.ring" && q["filters"]["type_filters"]["filters"]["rarity"]["option"] == "nonunique");
        CHECK(q["stats"].size() == 1 && q["stats"][0]["type"] == "and" && q["stats"][0]["filters"].size() == 3 && !q["filters"].contains("equipment_filters"));
        f.missing = 1; f.sameBase = true; row("Item level")->on = true; row("Rarity of Items")->max = 50; row("Total maximum life")->min.reset();
        q = json::parse(ComposeCheck(f, "securable"))["query"];
        CHECK(q["type"] == "Sapphire Ring" && q["stats"][0]["type"] == "count" && q["stats"][0]["value"]["min"] == 2 && q["filters"]["type_filters"]["filters"]["ilvl"]["min"] == 82);
        bool bounds = false, open = false; for (const json& x : q["stats"][0]["filters"]) { bounds |= x.contains("value") && x["value"].value("max", 0.0) == 50; open |= !x.contains("value"); } CHECK(bounds && open);
        Tick(f, Pick::Exact, 10); CHECK(row("to Fire Resistance")->on && row("to Fire Resistance")->min == 40 && !row("Total elemental")->on && f.missing == 0);
        Tick(f, Pick::Base, 10); CHECK(f.Mods() == 0); q = json::parse(ComposeCheck(f, "any"))["query"]; CHECK(q["stats"][0]["filters"].empty() && q["type"] == "Sapphire Ring");
        Item u; u.base = "Heavy Belt"; u.name = "Headhunter"; u.rarity = Rarity::Unique; u.stats = { { "base_maximum_life", "+60 to maximum Life", 60, 0 } };
        const CheckForm uf = MakeForm(u, "accessory.belt", t, nullptr, 10); CHECK(uf.Mods() == 1); { Item n = u; n.stats[0].fixed = true; CHECK(MakeForm(n, "accessory.belt", t, nullptr, 10).Mods() == 0); } q = json::parse(ComposeCheck(uf, "any"))["query"]; CHECK(q["name"] == "Headhunter" && q["type"] == "Heavy Belt");
        Item w; w.base = "Crude Bow"; w.rarity = Rarity::Rare; w.stats = { { "local_physical_damage_+%", "100% increased Physical Damage", 100, 0 } }; const Weapon bow{ 10, 20, 1000 };
        f = MakeForm(w, "weapon.bow", t, &bow, 0); CHECK(row("Physical damage per second") && row("Physical damage per second")->value == 36 && row("Physical damage per second")->on && !row("increased Physical Damage")->on);
        q = json::parse(ComposeCheck(f, "any"))["query"]; CHECK(q["filters"]["equipment_filters"]["filters"]["pdps"]["min"] == 36);
        Item b; b.base = "Iron Ring"; b.rarity = Rarity::Normal; b.crafting = b.byLevel = true; b.itemLevel = 80; f = MakeForm(b, "accessory.ring", t, nullptr, 10); q = json::parse(ComposeCheck(f, "any"))["query"];
        CHECK(q["type"] == "Iron Ring" && q["filters"]["type_filters"]["filters"]["ilvl"]["min"] == 80 && q["filters"]["type_filters"]["filters"]["rarity"]["option"] == "normal");
        {   // modifiers still to be revealed: asked for by how many there are
            CHECK(IsUnrevealed("UniqueHeartJewelVeiledPrefix1", "") && IsUnrevealed("VeiledSuffix", "") && IsUnrevealed("", "veiled_mod_type") && !IsUnrevealed("UniqueWatcherVeiledMinionLife", "minion_maximum_life_+%") && !IsUnrevealed("", ""));
            const auto count = [](const std::string& body) { const json all = json::parse(body)["query"]["stats"]; for (const json& g : all) for (const json& s : g["filters"]) if (s["id"] == kUnrevealed) return s["value"]["min"].get<double>(); return 0.0; };
            Item n; n.base = "Diamond"; n.name = "Heart of the Well"; n.rarity = Rarity::Unique; n.listed = true; Item none = n; n.unrevealed = 4; CHECK(ItemKey(n) != ItemKey(none));
            Search s = BuildSearch(n, "jewel", t, {}); CHECK(!s.weak && count(s.body) == 4 && json::parse(s.body)["query"]["name"] == "Heart of the Well" && s.wider.size() == 1 && count(s.wider[0]) == 1); CHECK(count(BuildSearch(none, "jewel", t, {}).body) == 0);
            CheckForm g = MakeForm(n, "jewel", t, nullptr, 10); CHECK(g.Mods() == 1 && count(ComposeCheck(g, "any")) == 4); Tick(g, Pick::Base, 10); CHECK(count(ComposeCheck(g, "any")) == 0); Tick(g, Pick::Exact, 10); CHECK(count(ComposeCheck(g, "any")) == 4);
            n.stats = { { "base_maximum_life", "+60 to maximum Life", 60, 0 } }; s = BuildSearch(n, "jewel", t, {}); CHECK(!s.weak && count(s.body) == 4);
            Item r; r.base = "Sapphire Ring"; r.rarity = Rarity::Rare; r.all = true; r.unrevealed = 1; r.stats = n.stats; CHECK(count(BuildSearch(r, "accessory.ring", t, {}).body) == 0); g = MakeForm(r, "accessory.ring", t, nullptr, 10); CHECK(count(ComposeCheck(g, "any")) == 0); Tick(g, Pick::Exact, 10); CHECK(count(ComposeCheck(g, "any")) == 1);
        }
        {   // unidentified ones: only among those, by the name when its picture tells it
            const auto of = [](const std::string& body, const char* group, const char* id) { const json e = json::parse(body)["query"]["filters"]; return e.contains(group) && e[group]["filters"].contains(id) ? e[group]["filters"][id] : json(); };
            const auto unid = [&](const std::string& body) { return of(body, "misc_filters", "identified") == json{ { "option", "false" } }; };
            Item n; n.base = "Heavy Belt"; n.name = "Headhunter"; n.rarity = Rarity::Unique; n.itemLevel = 80; Item known = n; n.identified = false; CHECK(ItemKey(n) != ItemKey(known));
            Search s = BuildSearch(n, "accessory.belt", t, {}); json x = json::parse(s.body)["query"]; CHECK(unid(s.body) && x["name"] == "Headhunter" && x["type"] == "Heavy Belt" && x["stats"][0]["filters"].empty() && s.wider.empty() && !s.weak && of(s.body, "type_filters", "ilvl").is_null());
            CHECK(!unid(BuildSearch(known, "accessory.belt", t, {}).body));
            CheckForm g = MakeForm(n, "accessory.belt", t, nullptr, 10); CHECK(g.unidentified && unid(ComposeCheck(g, "any")) && json::parse(ComposeCheck(g, "any"))["query"]["name"] == "Headhunter"); g.unidentified = false; CHECK(!unid(ComposeCheck(g, "any")));
            CHECK(!MakeForm(known, "accessory.belt", t, nullptr, 10).unidentified);
            n.name.clear(); s = BuildSearch(n, "accessory.belt", t, {}); x = json::parse(s.body)["query"]; CHECK(unid(s.body) && !x.contains("name") && x["type"] == "Heavy Belt" && of(s.body, "type_filters", "rarity")["option"] == "unique");
            CHECK(!json::parse(ComposeCheck(MakeForm(n, "accessory.belt", t, nullptr, 10), "any"))["query"].contains("name"));
            Item r = n; r.rarity = Rarity::Rare; r.byLevel = true; s = BuildSearch(r, "accessory.belt", t, {}); CHECK(unid(s.body) && of(s.body, "type_filters", "rarity")["option"] == "rare" && of(s.body, "type_filters", "ilvl")["min"] == 80 && json::parse(s.body)["query"]["type"] == "Heavy Belt");
            CHECK(s.wider.size() == 1 && unid(s.wider[0]) && of(s.wider[0], "type_filters", "ilvl").is_null());
            g = MakeForm(r, "accessory.belt", t, nullptr, 10); const std::string b = ComposeCheck(g, "any"); CHECK(!g.canWiden && unid(b) && of(b, "type_filters", "rarity")["option"] == "rare" && of(b, "type_filters", "ilvl")["min"] == 80 && json::parse(b)["query"]["stats"].size() == 1);
            r.rarity = Rarity::Magic; CHECK(of(BuildSearch(r, "accessory.belt", t, {}).body, "type_filters", "rarity")["option"] == "magic");
        }
        Item c; c.base = "Divine Orb"; c.rarity = Rarity::Other; f = MakeForm(c, "", t, nullptr, 10); q = json::parse(ComposeCheck(f, "any"))["query"]; CHECK(q["type"] == "Divine Orb" && !q["filters"].contains("misc_filters") && !q["filters"].contains("type_filters"));
        // Empty prefixes and suffixes, and rune sockets: rows like the others
        { const auto statsOf = [&](const char* type) { json out = json::array(); const json all = json::parse(ComposeCheck(f, "any")); for (const json& g : all["query"]["stats"]) if (g["type"] == type) for (const json& e : g["filters"]) if (Has(e["id"].get<std::string>(), "empty_")) out.push_back(e); return out; };
          const auto asked = [&] { const json e = json::parse(ComposeCheck(f, "any"))["query"]["filters"]; return e.contains("equipment_filters") && e["equipment_filters"]["filters"].contains("rune_sockets") ? e["equipment_filters"]["filters"]["rune_sockets"] : json(); };
          Item g = r; g.prefixes = 1; g.suffixes = 3; f = MakeForm(g, "accessory.ring", t, nullptr, 10); const auto pre = [&] { return row("Empty prefixes"); }; const auto suf = [&] { return row("Empty suffixes"); };
          CHECK(pre() && pre()->on && pre()->value == 2 && pre()->min == 2 && suf() && !suf()->on && suf()->value == 0 && suf()->min == 1 && !row("Rune sockets")); const int ticked = f.Mods(); CHECK(ticked == 3);
          CHECK(statsOf("and").size() == 1 && statsOf("and")[0]["id"] == kEmptyPrefixes && statsOf("and")[0]["value"]["min"] == 2 && !Has(ComposeCheck(f, "any", false), "empty_"));
          f.missing = 1; CHECK(statsOf("count").empty() && statsOf("and").size() == 1); { const json s = json::parse(ComposeCheck(f, "any"))["query"]["stats"]; CHECK(s[0]["type"] == "count" && s[0]["value"]["min"] == 2 && s[0]["filters"].size() == 3); } f.missing = 0;
          pre()->min = 1; suf()->on = true; CHECK(statsOf("and").size() == 2 && statsOf("and")[0]["value"]["min"] == 1 && f.Mods() == ticked); suf()->min.reset(); suf()->max = 0; CHECK(statsOf("and").size() == 1 && statsOf("not").size() == 1 && !statsOf("not")[0].contains("value"));
          suf()->max.reset(); CHECK(statsOf("and").size() == 1 && statsOf("not").empty()); pre()->on = false; CHECK(ComposeCheck(f, "any") == ComposeCheck(f, "any", false));
          Tick(f, Pick::Exact, 10); CHECK(pre()->on && !suf()->on); Tick(f, Pick::Base, 10); CHECK(!pre()->on);
          g.corrupted = true; f = MakeForm(g, "accessory.ring", t, nullptr, 10); CHECK(pre() && !pre()->on && pre()->value == 2); g.corrupted = false; f = MakeForm(g, "accessory.ring", t, nullptr, 10, false); CHECK(pre() && !pre()->on);
          f = MakeForm(r, "accessory.ring", t, nullptr, 10); CHECK(pre() && pre()->unknown && !pre()->on);   // could not be told
          Item j; j.base = "Emerald"; j.rarity = Rarity::Rare; j.prefixes = 1; j.suffixes = 2; f = MakeForm(j, "jewel", t, nullptr, 10); CHECK(pre()->on && pre()->value == 1 && suf()->value == 0); j.rarity = Rarity::Magic; f = MakeForm(j, "jewel", t, nullptr, 10); CHECK(pre()->unknown);
          j.suffixes = 0; f = MakeForm(j, "jewel", t, nullptr, 10); CHECK(pre()->value == 0 && suf()->value == 1 && suf()->on); f = MakeForm(j, "map.tablet", t, nullptr, 10); CHECK(!pre()); j.rarity = Rarity::Unique; f = MakeForm(j, "jewel", t, nullptr, 10); CHECK(!pre());
          Item many = r; many.prefixes = 2; many.suffixes = 2; many.stats = { { "a", "+30 to Strength", 30, 0 }, { "b", "+30 to Dexterity", 30, 0 }, { "c", "+30 to Intelligence", 30, 0 }, { "d", "+90 to maximum Mana", 90, 0 }, { "e", "10% increased Attack Speed", 10, 0 }, { "f", "+20% to Chaos Resistance", 20, 0 } }; f = MakeForm(many, "accessory.ring", t, nullptr, 10); CHECK(pre()->on && suf()->on && f.Mods() <= 4 && f.Mods() > 2);   // six at most
          Item b = r; b.base = "Iron Greaves"; b.sockets = 2; f = MakeForm(b, "armour.boots", t, nullptr, 10); CHECK(row("Rune sockets") && row("Rune sockets")->value == 2 && row("Rune sockets")->min == 2 && !row("Rune sockets")->on && asked().is_null());
          row("Rune sockets")->on = true; row("Rune sockets")->min = 1; row("Rune sockets")->max = 3; CHECK(asked()["min"] == 1 && asked()["max"] == 3); f = MakeForm(b, "armour.boots", t, nullptr, 10, true, true); CHECK(row("Rune sockets")->on && asked()["min"] == 2);
          b.sockets = 0; f = MakeForm(b, "armour.boots", t, nullptr, 10, true, true); CHECK(row("Rune sockets") && row("Rune sockets")->value == 0 && !row("Rune sockets")->on && !row("Rune sockets")->unknown); b.socketsKnown = false; f = MakeForm(b, "weapon.bow", t, nullptr, 10); CHECK(row("Rune sockets")->unknown);
          f = MakeForm(b, "armour.quiver", t, nullptr, 10); CHECK(!row("Rune sockets")); }
        CHECK(Keys::Allowed('E', MOD_CONTROL) && !Keys::Allowed('E', 0) && !Keys::Allowed('E', MOD_SHIFT) && Keys::Allowed(VK_F7, 0) && !Keys::Allowed(VK_ESCAPE, 0));
    }

    // Every modifier of a unique has a row: choices by their name, several lines each, and what the site does not know.
    {
        const auto uniq = [](const char* name, const char* base, std::vector<Stat> stats) { Item i; i.base = base; i.name = name; i.rarity = Rarity::Unique; i.listed = true; i.itemLevel = 82; i.stats = std::move(stats); return i; };
        const auto mods = [](const CheckForm& f) { std::vector<CheckRow> out; for (const CheckRow& r : f.rows) if (r.kind == CheckRow::Mod || r.kind == CheckRow::Implicit || r.kind == CheckRow::Enchant) out.push_back(r); return out; };
        Item pale = uniq("Pale Sovereign's Demand", "Diamond", { { "unique_jewel_conquerors_demand_lesser_affinity_selection", "", 14, 0 }, { "unique_jewel_conquerors_demand_medium_affinity_selection", "", 26, 0 } });
        CheckForm f = MakeForm(pale, "jewel", t, nullptr, 10); auto m = mods(f);
        CHECK(m.size() == 2 && m[0].on && m[1].on && m[0].choice && !m[0].valued);
        const auto has = [&](const char* id, const char* text) { return std::any_of(m.begin(), m.end(), [&](const CheckRow& r) { return r.id == id && r.text == text; }); };
        CHECK(has("explicit.stat_1867001943|14", "Grants Lesser Influence Affinity") && has("explicit.stat_3850797892|26", "Grants Moderate Welling Affinity"));
        const std::string q = ComposeCheck(f, "any"); CHECK(Has(q, "explicit.stat_1867001943|14") && Has(q, "explicit.stat_3850797892|26"));
        pale.stats[0].v0 = 999; f = MakeForm(pale, "jewel", t, nullptr, 10); m = mods(f); CHECK(m.size() == 1);   // a choice the site does not have, and no text for it
        pale.stats[0].text = "Grants Lesser New Affinity"; f = MakeForm(pale, "jewel", t, nullptr, 10); m = mods(f); CHECK(m.size() == 2);
        { const auto odd = std::find_if(f.rows.begin(), f.rows.end(), [](const CheckRow& r) { return r.text == "Grants Lesser New Affinity"; }); CHECK(odd != f.rows.end() && !odd->Searchable() && !odd->on); }
        for (const Pick p : { Pick::Suggested, Pick::Exact, Pick::Base }) { Tick(f, p, 10); CHECK(std::none_of(f.rows.begin(), f.rows.end(), [](const CheckRow& r) { return !r.Searchable() && r.on; }) && !Has(ComposeCheck(f, "any"), "\"id\":\"\"")); }

        // A timeless jewel: whose name it bears, and the seed only where the very same is asked for
        f = MakeForm(uniq("Heroic Tragedy", "Timeless Jewel", { { kTimeless, "6417", 22, 6417 } }), "jewel", t, nullptr, 10); m = mods(f);
        CHECK(m.size() == 1 && m[0].id == "explicit.stat_3418580811|22" && Has(m[0].text, "Remembrancing 6417 songworthy deeds by the line of Medved") && !m[0].min && !m[0].max);
        Tick(f, Pick::Exact, 10); m = mods(f); CHECK(m.size() == 1 && m[0].min == 6417 && m[0].max == 6417);

        // Choices known only by their text have a number as well
        f = MakeForm(uniq("Prism of Belief", "Diamond", { { "unknown_key", "+2 to Level of all Spark Skills", 2, 0 } }), "jewel", t, nullptr, 10); m = mods(f);
        CHECK(m.size() == 1 && m[0].id == "explicit.stat_448592698|154" && m[0].valued && m[0].value == 2);

        // The lines of a modifier
        LineTable lines; std::ifstream in(std::filesystem::path(argv[3]).parent_path() / "lines.txt"); lines.Load(in);
        CHECK(lines.Size() > 1000 && !lines.Find("NoSuchMod"));
        const auto* two = lines.Find("LocalIncreasedPhysicalDamagePercentAndAccuracyRating1"); CHECK(two && two->size() == 2 && LineTable::Needs(*two) == 2);
        if (two) { const auto s = LineTable::Expand(*two, { 23, 41 }, false, false); CHECK(s.size() == 2 && s[0].text == "23% increased Physical Damage" && s[0].v0 == 23 && s[1].text == "+41 to Accuracy Rating" && s[1].v0 == 41 && s[1].key == "local_accuracy_rating");
            Item r; r.base = "Crude Bow"; r.rarity = Rarity::Rare; r.stats = s; f = MakeForm(r, "weapon.bow", t, nullptr, 10); m = mods(f); CHECK(m.size() == 2 && m[0].valued && m[1].valued); }
        LineTable own; { std::istringstream text("=A\nk1\t2\t-1\t0\t+{2:0.5} metres,\\n{1:1} times\nbroken\n"); own.Load(text); } CHECK(own.Size() == 1 && own.Find("A") && own.Find("A")->size() == 1 && LineTable::Needs(*own.Find("A")) == 3);
        { const auto s = LineTable::Expand(*own.Find("A"), { 1, 2, 5 }, false, false); CHECK(s.size() == 1 && s[0].text == "+2.5 metres,\n2 times" && s[0].v0 == 5); CHECK(LineTable::Expand(*own.Find("A"), { 1, 2 }, false, false)[0].text == "+# metres,\n2 times"); }

        // Which number of the text the site means
        const auto value = [](const char* text, const char* site, float v0 = 1) { return StatValue(Stat{ "x", text, v0, 0 }, site); };
        CHECK(value("Creates Ground for 4 seconds, dealing 500% of your Life", "Creates Ground for 4 seconds, dealing #% of your Life") == 500 && !value("Has 3 Sockets", "Has 3 Sockets") && value("-1.5 seconds to the timer", "-# seconds to the timer") == 1.5);
        CHECK(value("Adds 8 to 12 Damage", "Adds # to # Damage") == 10 && value("20% reduced Speed", "#% increased Speed", -20) == -20);
    }
    // The values the SDK does not tell, from the item in memory
    {
        std::map<uintptr_t, std::vector<uint8_t>> memory; uintptr_t next = 0x100000;
        const auto make = [&](size_t size) { const uintptr_t at = next; next += 0x10000; memory[at].resize(size); return at; };
        const auto put = [&](uintptr_t at, const auto& v) { auto it = std::prev(memory.upper_bound(at)); std::memcpy(it->second.data() + (at - it->first), &v, sizeof(v)); };
        const auto read = [&](uintptr_t at, void* to, size_t size) { auto it = memory.upper_bound(at); if (it == memory.begin()) return false; --it; if (at - it->first + size > it->second.size()) return false; std::memcpy(to, it->second.data() + (at - it->first), size); return true; };
        const auto span = [&](uintptr_t at, uintptr_t first, size_t size) { put(at, uint64_t{ first }); put(at + 8, uint64_t{ first + size }); put(at + 16, uint64_t{ first + size }); };
        const uintptr_t item = make(0x100), details = make(0x80), lookup = make(0x80), parts = make(16), names = make(32), name = make(8), other = make(8), part = make(0x600), mod = make(0x40), values = make(12), row = make(0x10), id = make(20);
        put(item + 8, uint64_t{ details }); span(item + 0x10, parts, 16); put(details + 0x28, uint64_t{ lookup }); span(lookup + 0x28, names, 32);
        put(names, uint64_t{ other }); put(names + 16, uint64_t{ name }); put(names + 24, 1); put(other, "Base"); put(name, "Mods"); put(parts + 8, uint64_t{ part });
        put(part + 8, uint64_t{ item }); span(part + 0xB8, mod, 0x40); span(mod, values, 12); put(mod + 0x28, uint64_t{ row }); put(row, uint64_t{ id }); put(id, u"Timeless"); put(values, 6); put(values + 4, 6417); put(values + 8, 2);
        const auto got = ReadModValues(item, read); CHECK(got.size() == 1 && got[0].id == "Timeless" && got[0].values == (std::vector<float>{ 6, 6417, 2 }));
        put(part + 8, uint64_t{ item + 8 }); CHECK(ReadModValues(item, read).empty()); put(part + 8, uint64_t{ item });   // not this item's
        put(part + 0xC0, uint64_t{ mod + 0x3F }); CHECK(ReadModValues(item, read).empty()); CHECK(ReadModValues(0, read).empty() && ReadModValues(0x5000000, read).empty());
    }

    // The shortcut is taken while it is asked for, given back when it is not, and tried again after another program had it
    { const UINT mods = MOD_CONTROL | MOD_ALT | MOD_SHIFT; const auto free = [&](UINT key) { const bool ok = RegisterHotKey(nullptr, 99, mods, key); if (ok) UnregisterHotKey(nullptr, 99); return ok; };
      Keys k; k.Start(); const auto ask = [&](int key, int ms) { for (int i = 0; i < ms; i += 20) { k.Want({ key, mods }); Sleep(20); } };
      CHECK(free(VK_F11)); ask(VK_F11, 200); CHECK(!free(VK_F11) && !k.Refused()); ask(VK_F12 - 2, 200); CHECK(free(VK_F11) && !free(VK_F12 - 2)); ask(0, 200); CHECK(free(VK_F12 - 2));
      ask(VK_F11, 200); Sleep(1700); CHECK(free(VK_F11));   // no frames any more
      RegisterHotKey(nullptr, 98, mods, VK_F9); ask(VK_F9, 200); CHECK(k.Refused()); UnregisterHotKey(nullptr, 98); ask(VK_F9, 1200); CHECK(!k.Refused() && !free(VK_F9));
      k.Stop(); CHECK(free(VK_F9)); k.Start(); ask(VK_F9, 200); CHECK(!free(VK_F9)); }

    // Usage of the last hours must not count as usage of the last seconds
    { Limiter l({ { 5, 10 } }, 80); l.Update("5:10:60,15:60:300,30:300:1800,600:21600:3600", "1:10:0,1:60:0,1:300:0,300:21600:0", 5000000); CHECK(l.WaitSeconds(5000000) == 0);
      Limiter m({ { 5, 10 } }, 80); m.Update("5:10:60,15:60:300,30:300:1800,600:21600:3600", "1:10:0,1:60:0,24:300:0,24:21600:0", 5000000); const auto w = m.WaitSeconds(5000000); CHECK(w > 60 && w <= 301); }

    // Cache
    { Cache c; c.Put(7, { State::Priced, 12.5f, 10, 20, 8, true, false, 1000, "Ring" }); c.Put(8, { State::NoListings, 0, 0, 0, 0, false, false, 1000, "X" });
      Cache d; CHECK(d.Load(c.Save("L"), "L") && d.Size() == 2 && d.Find(7)->chaos == 12.5f); CHECK(!d.Load(c.Save("L"), "M") && d.Size() == 0); CHECK(!d.Load("{broken", "L"));
      CHECK(!Cache::Stale(*c.Find(7), 1000 + 47 * 3600, 48)); CHECK(Cache::Stale(*c.Find(7), 1000 + 48 * 3600, 48)); CHECK(Cache::Stale(*c.Find(8), 1000 + 48 * 3600, 48) && !Cache::Stale(*c.Find(8), 1000 + 47 * 3600, 48));
      c.Prune(1000 + 15 * 86400); CHECK(c.Size() == 0); }

    // A file from before 0.6.0, with the version in it, and one from before that
    { Cache d; for (const char* l : { "", ",\"0.5.1|x\"" }) CHECK(d.Load(std::string(R"({"version":1,"league":"L","items":[["7",2,5.0,5.0,5.0,3,true,false,1000,"Ring")") + l + "]]}", "L") && d.Find(7)->chaos == 5 && !Cache::Stale(*d.Find(7), 1001, 6)); }

    // The whole service with a made-up site and clock
    const auto dir = std::filesystem::temp_directory_path() / "marketpricer_test"; std::filesystem::remove_all(dir);
    int64_t now = 2000000000; int searches = 0, fetches = 0, fail = 0; bool empty = false; std::vector<int64_t> when; std::string lastBody;
    std::function<void()> during;
    bool noneFree = false;   // nobody sells one with empty prefixes or suffixes
    const auto site = [&](const std::string& path, const std::string& body) {
        Answer a; a.ok = true; a.status = 200;
        if (Has(path, "data/stats")) a.body = stats;
        else if (Has(path, "data/items")) a.body = *ReadWhole(argv[4]);
        else if (Has(path, "data/leagues")) a.body = R"({"result":[{"id":"Test League","realm":"poe2"},{"id":"Standard","realm":"poe2"}]})";
        else if (Has(path, "/search/")) {
            CHECK(Has(path, "Test%20League"));
            ++searches; when.push_back(now); lastBody = body; if (during) during();
            if (fail == 429) { a.status = 429; a.headers["retry-after"] = "120"; }
            else if (fail) { a.ok = false; a.status = 0; }
            else a.body = empty || (noneFree && Has(body, "empty_")) ? R"({"id":"q","result":[]})" : R"({"id":"q","result":["a","b"]})";
        } else { ++fetches; a.body = R"({"result":[{"listing":{"account":{"name":"x"},"price":{"amount":2,"currency":"divine"}}},null,{"listing":{"account":{"name":"y"},"price":{"amount":3,"currency":"divine"}}}]})"; }
        return a;
    };
    const auto clock = [&] { return now; };
    const auto run = [&](Service& s, int64_t seconds) { const int64_t end = now + seconds; for (int i = 0; now < end && i < 100000; ++i) now += s.Step(); };
    const auto item = std::make_shared<Item>(ring); const uint64_t key = ItemKey(ring);
    {
        { const auto roll = [&](const char* id, bool corrupted, float v, bool implicit = false) { Stat st; st.v0 = v; st.implicit = implicit; Service(dir, argv[3], site, clock).Rolls(id, corrupted, st); return st; };
          CHECK(roll("UniqueMovementVelocity1", false, 11).fixed && roll("UniqueMovementVelocity1", true, 10).fixed && !roll("UniqueMovementVelocity1", true, 11).fixed && roll("UniqueMovementVelocity1", true, 11).width == 0);
          CHECK(roll("BeltImplicitCharmSlots3", false, 2, true).width == 2 && !roll("BeltImplicitCharmSlots3", false, 2, true).fixed && roll("BeltImplicitCharmSlots1", false, 1, true).fixed && roll("NoSuchImplicit", false, 1, true).fixed && !roll("NoSuchMod", false, 1).fixed && roll("NoSuchMod", false, 1).width == -1); }
        Service sv(dir, argv[3], site, clock); sv.SetRates({ rate.begin(), rate.end() });
        run(sv, 3);
        CHECK(sv.Look(key, item, Place::Stash).state == State::Waiting);
        run(sv, 10); CHECK(searches == 1 && fetches == 1);
        const Price p = sv.Look(key, item, Place::Stash); CHECK(p.state == State::Priced && p.chaos >= 200 && p.chaos <= 300);
        run(sv, 600); CHECK(searches == 1);                     // known: never asked again
    }
    {
        Service sv(dir, argv[3], site, clock); Settings six; six.hours = 6; sv.Configure(six); sv.SetRates({ rate.begin(), rate.end() });
        run(sv, 2); CHECK(sv.Look(key, item, Place::Stash).state == State::Priced); CHECK(searches == 1);   // after a restart too
        now += 5 * 3600; CHECK(sv.Look(key, item, Place::Stash).state == State::Priced); run(sv, 5); CHECK(searches == 1);
        now += 2 * 3600; const Price old = sv.Look(key, item, Place::Stash); CHECK(old.state == State::Priced);   // over 6 hours: the old one shows
        run(sv, 30); CHECK(searches == 2);                                                                          // ... and is searched again
        fail = 429; Item r2 = ring; r2.stats[0].v0 = 81; const auto i2 = std::make_shared<Item>(r2);
        sv.Look(ItemKey(r2), i2, Place::Inventory); const int before = searches; run(sv, 100); CHECK(searches == before + 1);   // told to wait: waits
        fail = 0; run(sv, 60); CHECK(sv.Look(ItemKey(r2), i2, Place::Inventory).state == State::Priced);
        empty = true; Item r3 = ring; r3.stats[0].v0 = 82; const auto i3 = std::make_shared<Item>(r3); const int b3 = searches;
        sv.Look(ItemKey(r3), i3, Place::Inventory); run(sv, 60); CHECK(searches == b3 + 2); CHECK(sv.Look(ItemKey(r3), i3, Place::Inventory).state == State::NoListings);
        empty = false; CHECK(sv.Look(ItemKey(junk), std::make_shared<Item>(junk), Place::Stash).state == State::Waiting); const int b4 = searches; run(sv, 20);
        CHECK(sv.Look(ItemKey(junk), std::make_shared<Item>(junk), Place::Stash).state == State::Weak && searches == b4);
        // A full stash tab
        when.clear(); std::vector<std::shared_ptr<Item>> many;
        for (int i = 0; i < 144; ++i) { Item x = ring; x.stats[0].v0 = 200.f + i; many.push_back(std::make_shared<Item>(x)); sv.Look(ItemKey(x), many.back(), Place::Stash); }
        Item rit = ring; rit.stats[0].v0 = 999; const auto ir = std::make_shared<Item>(rit); sv.Look(ItemKey(rit), ir, Place::Ritual);
        const int64_t t0 = now; run(sv, 1); run(sv, 5); CHECK(sv.Look(ItemKey(rit), ir, Place::Ritual).state == State::Priced);   // ritual first
        while (sv.GetStatus().waiting && now < t0 + 7200) { run(sv, 10); for (auto& x : many) sv.Look(ItemKey(*x), x, Place::Stash); }
        CHECK(sv.GetStatus().waiting == 0); std::printf("a tab of 144 rares: %lld min\n", static_cast<long long>((now - t0) / 60));
        bool gap = true; for (size_t i = 1; i < when.size(); ++i) gap = gap && when[i] - when[i - 1] >= 2; CHECK(gap);
        fail = 1; Item r5 = ring; r5.stats[0].v0 = 83; sv.Look(ItemKey(r5), std::make_shared<Item>(r5), Place::Inventory); const int b5 = searches; run(sv, 600); CHECK(searches - b5 <= 6);
        fail = 0;
    }
    {   // cleared: searched again, and gone from the file without waiting for a search
        Service sv(dir, argv[3], site, clock); sv.SetRates({ rate.begin(), rate.end() }); run(sv, 2); CHECK(sv.GetStatus().prices > 100);
        sv.Forget(); run(sv, 40); CHECK(sv.GetStatus().prices == 0);
        bool gone = false; for (const auto& f : std::filesystem::directory_iterator(dir)) if (f.path().filename().string().starts_with("prices_")) gone = json::parse(*ReadWhole(f.path()))["items"].empty();
        CHECK(gone); CHECK(sv.Look(key, item, Place::Stash).state == State::Waiting);
    }
    // Kept for 6 hours, or until the player asks: also after a restart, an update and with other options
    for (const int hours : { 6, 0 }) {
        std::filesystem::remove_all(dir); searches = fetches = fail = 0; empty = false; now += 100000; Settings keep; keep.hours = hours; Item none = ring; none.stats[0].v0 = 77; const auto n = std::make_shared<Item>(none);
        { Service sv(dir, argv[3], site, clock); sv.Configure(keep); sv.SetRates({ rate.begin(), rate.end() }); run(sv, 3); sv.Look(key, item, Place::Stash); run(sv, 900); CHECK(searches == 1);
          empty = true; sv.Look(ItemKey(none), n, Place::Stash); run(sv, 900); empty = false; keep.search.exactBase = true; sv.Configure(keep); }
        const int b = searches; now += hours ? 4 * 3600 : 90 * 86400; Service sv(dir, argv[3], site, clock); sv.Configure(keep); sv.SetRates({ rate.begin(), rate.end() }); run(sv, 5);
        const auto look = [&] { sv.Look(key, item, Place::Stash); sv.Look(ItemKey(none), n, Place::Stash); run(sv, 900); };
        CHECK(sv.Look(key, item, Place::Stash).state == State::Priced && sv.Look(ItemKey(none), n, Place::Stash).state == State::NoListings); run(sv, 900); look(); CHECK(searches == b);
        CHECK(sv.First(key, item)); run(sv, 900); CHECK(searches == b + 1); look(); CHECK(searches == b + 1);
        now += 6 * 3600; CHECK(sv.Look(key, item, Place::Stash).state == State::Priced); look(); CHECK(searches == (hours ? b + 3 : b + 1)); look(); CHECK(searches == (hours ? b + 3 : b + 1));
    }
    // A scan of the stash: with the background search off, every item once, also with the tab closed; again only after 6 hours
    {
        std::filesystem::remove_all(dir); searches = fetches = fail = 0; now += 100000; Settings off; off.enabled = false; Service sv(dir, argv[3], site, clock); sv.Configure(off); sv.SetRates({ rate.begin(), rate.end() }); run(sv, 3);
        std::vector<std::shared_ptr<Item>> tab; for (int i = 0; i < 40; ++i) { Item one = ring; one.all = true; one.stats[0].v0 = 40 + i; tab.push_back(std::make_shared<Item>(one)); }
        const auto scan = [&] { int n = 0; for (const auto& i : tab) n += sv.Scan(ItemKey(*i), i); return n; };
        CHECK(sv.Known(ItemKey(*tab[0])).state == State::None); CHECK(scan() == 40 && sv.GetStatus().scanning == 40 && sv.Known(ItemKey(*tab[0])).state == State::Waiting);
        sv.ClearQueue(); CHECK(sv.GetStatus().scanning == 40);   // a changed option does not end it
        run(sv, 5000); CHECK(searches == 40 && sv.GetStatus().scanning == 0); for (const auto& i : tab) CHECK(sv.Known(ItemKey(*i)).state == State::Priced);
        CHECK(scan() == 0); now += 90 * 86400; run(sv, 100); CHECK(searches == 40 && sv.Known(ItemKey(*tab[7])).state == State::Priced);
        CHECK(scan() == 40); sv.ClearQueue(true); CHECK(sv.GetStatus().scanning == 0); run(sv, 10); sv.Stop(); now -= 90 * 86400;
        // After a restart: the saved prices show with the search off, and a scan pressed before they are read asks for nothing again
        { Service later(dir, argv[3], site, clock); later.Configure(off); later.SetRates({ rate.begin(), rate.end() }); later.Known(ItemKey(*tab[0])); run(later, 20); CHECK(later.Known(ItemKey(*tab[0])).state == State::Priced); }
        Service later(dir, argv[3], site, clock); later.Configure(off); later.SetRates({ rate.begin(), rate.end() }); for (const auto& i : tab) later.Scan(ItemKey(*i), i); run(later, 5000); CHECK(searches == 40 && later.GetStatus().scanning == 0);
    }
    // What the player asked for runs on by itself: three seconds after an item is done, a wider search of the same item at once.
    {
        std::filesystem::remove_all(dir); searches = fetches = fail = 0; empty = false; now += 100000; Settings off; off.enabled = false; Service sv(dir, argv[3], site, clock); sv.Configure(off); sv.SetRates({ rate.begin(), rate.end() }); run(sv, 3);
        when.clear(); for (int i = 0; i < 5; ++i) { Item x = ring; x.all = true; x.stats[0].v0 = 600.f + i; sv.Scan(ItemKey(x), std::make_shared<Item>(x)); } run(sv, 100);
        CHECK(when.size() == 5); for (size_t i = 1; i < when.size(); ++i) CHECK(when[i] - when[i - 1] >= 3 && when[i] - when[i - 1] <= 5);
        // Refused again and again: given up with the reason, and the next one is still searched
        fail = 400; Item bad = ring; bad.stats[0].v0 = 700; const uint64_t k = ItemKey(bad); sv.First(k, std::make_shared<Item>(bad)); run(sv, 900); CHECK(!sv.IsFirst(k) && !sv.Failure(k).empty() && !sv.TakeLog().empty() && sv.TakeLog().empty());
        fail = 0; run(sv, 400); sv.First(k, std::make_shared<Item>(bad)); CHECK(sv.Failure(k).empty()); run(sv, 60); CHECK(sv.Known(k).state == State::Priced);
    }
    {   // lines that only some copies have
        DrawnTable d; std::istringstream lines("Voices\tAdds 3 Jewel Socket Passive Skills\nCursecarver\tFirst\\nSecond\n"); d.Load(lines); Item v; v.rarity = Rarity::Unique; v.name = "Voices"; Stat s; s.fixed = true; s.text = "Adds 3 Jewel Socket Passive Skills"; v.stats = { s }; s.text = "Something fixed"; v.stats.push_back(s);
        d.Mark(v); CHECK(v.stats[0].drawn && !v.stats[1].drawn); v.name = "Another"; v.stats[0].drawn = false; v.stats[0].fixed = true; d.Mark(v); CHECK(!v.stats[0].drawn);
        Item a, b; a.rarity = b.rarity = Rarity::Unique; a.name = b.name = "From Nothing"; s = {}; s.v0 = 16777300; a.stats = { s }; s.v0 = 16777302; b.stats = { s }; CHECK(ItemKey(a) != ItemKey(b));
    }
    // "Search this first": before the ritual and everything else, the last asked for first, without the pause between
    // two items, over the background's share, also with the search by itself off
    {
        std::filesystem::remove_all(dir); searches = fetches = fail = 0; empty = false; now += 100000;
        Service sv(dir, argv[3], site, clock); sv.SetRates({ rate.begin(), rate.end() });
        const auto one = [&](float roll) { Item x = ring; x.stats[0].v0 = roll; return std::make_shared<Item>(x); };
        const auto a = one(301), b = one(302), rit = one(303), done = one(304), early = one(308);
        const auto price = [&](const std::shared_ptr<Item>& x) { return sv.Look(ItemKey(*x), nullptr, Place::Stash).state == State::Priced; };
        for (int i = 0; i < 40; ++i) { const auto x = one(400.f + i); sv.Look(ItemKey(*x), x, Place::Stash); }
        CHECK(sv.First(ItemKey(*early), early)); for (int i = 0; i < 50 && searches < 1; ++i) now += (std::max<int64_t>)(1, sv.Step()); CHECK(price(early)); searches = 0;   // before the site's lists were there
        for (int i = 0; i < 40; ++i) { const auto x = one(400.f + i); sv.Look(ItemKey(*x), x, Place::Stash); }
        sv.Look(ItemKey(*rit), rit, Place::Ritual); sv.Look(ItemKey(*a), a, Place::Stash);
        CHECK(sv.First(ItemKey(*a), a) && sv.First(ItemKey(*b), b) && sv.IsFirst(ItemKey(*a)) && !sv.IsFirst(ItemKey(*rit)));
        for (int i = 0; i < 50 && searches < 1; ++i) now += (std::max<int64_t>)(1, sv.Step()); CHECK(price(b) && !price(a) && !price(rit));
        const int64_t at = now; sv.Step(); CHECK(searches == 2 && now == at && price(a) && !price(rit) && !sv.IsFirst(ItemKey(*a)));
        CHECK(!sv.First(ItemKey(*a), a)); now += 61; CHECK(sv.First(ItemKey(*a), a) && price(a)); const int again = searches; sv.Step(); CHECK(searches == again + 1);
        run(sv, 200); const int used = searches; CHECK(sv.GetStatus().waiting > 10); sv.First(ItemKey(*done), done); run(sv, 12); CHECK(price(done) && searches > used);
        empty = true; const auto rare = one(305); sv.First(ItemKey(*rare), rare); run(sv, 120); CHECK(sv.Look(ItemKey(*rare), nullptr, Place::Stash).state == State::NoListings); empty = false;
        sv.ClearQueue(); Settings off; off.enabled = false; sv.Configure(off); const auto c = one(306), d = one(307); now += 400; const int quiet = searches;
        sv.Look(ItemKey(*c), c, Place::Ritual); run(sv, 60); CHECK(searches == quiet && !price(c));
        sv.First(ItemKey(*d), d); CHECK(sv.Look(ItemKey(*d), d, Place::Stash).state == State::Waiting); run(sv, 60); CHECK(searches == quiet + 1 && price(d) && !price(c));
        fail = 429; sv.First(ItemKey(*c), c); const int told = searches; run(sv, 100); CHECK(searches == told + 1); fail = 0; run(sv, 60); CHECK(price(c));
    }
    {   // awake at once for it, and not busy while it has to wait
        std::filesystem::remove_all(dir); std::atomic<int> asked = 0, steps = 0; std::atomic<bool> refuse = false; std::mutex one;
        Service sv(dir, argv[3], [&](const std::string& path, const std::string& body) { std::lock_guard l(one); ++asked; if (refuse) return Answer{}; return site(path, body); }, [&] { ++steps; return static_cast<int64_t>(std::time(nullptr)); });
        sv.SetRates({ rate.begin(), rate.end() }); Settings off; off.enabled = false; sv.Configure(off); sv.Start(); Sleep(300);
        ULONGLONG t = GetTickCount64(); sv.First(key, item); while (sv.IsFirst(key) && GetTickCount64() - t < 4000) Sleep(5); CHECK(GetTickCount64() - t < 1000);
        refuse = true; Item other = ring; other.stats[0].v0 = 500; sv.First(ItemKey(other), std::make_shared<Item>(other)); Sleep(200); const int s = steps, n = asked; Sleep(1500); CHECK(steps - s < 100 && asked - n < 3); sv.Stop();
    }
    {   // the item whose tooltip shows, by the game's record
        std::map<uintptr_t, uintptr_t> memory; const auto read = [&](uintptr_t p, void* to, size_t size) { for (size_t i = 0; i < size; i += 8) { const auto it = memory.find(p + i); const uintptr_t v = it == memory.end() ? 0 : it->second; std::memcpy(static_cast<char*>(to) + i, &v, 8); } return true; };
        const auto known = [](uintptr_t p) { return p == 0x700000 || p == 0x700100; }; const uintptr_t root = 0x100000, manager = 0x200000, cell = 0x300000, other = 0x310000, kid = 0x320000;
        CHECK(!Hover::Find(0, read, known, true).item && !Hover::Find(root, read, known, true).item); memory[root + 0x90] = manager;
        CHECK(!Hover::Find(root, read, known, true).item);
        memory[cell + 0x4E0] = 0x700000; memory[other + 0x4E0] = 0x700100; memory[manager + 0x770] = other; CHECK(Hover::Find(root, read, known, false).item == 0x700100);
        memory[manager + 0x850] = cell; CHECK(Hover::Find(root, read, known, false).item == 0x700000 && Hover::Find(root, read, known, false).place == 0x850);
        memory[manager + 0x770] = 0; memory[manager + 0x850] = kid; memory[kid + 0xB8] = cell; CHECK(Hover::Find(root, read, known, false).item == 0x700000);   // a picture in the cell
        memory[kid + 0xB8] = 0; memory[kid + 0x10] = 0x400000; memory[kid + 0x18] = 0x400008; memory[0x400000] = other; CHECK(Hover::Find(root, read, known, false).item == 0x700100);   // the item on a child
        memory[manager + 0x850] = 0; memory[manager + 0x900] = cell; CHECK(!Hover::Find(root, read, known, false).item && Hover::Find(root, read, known, true).item == 0x700000 && Hover::Find(root, read, known, true).place == 0x900);
        memory[manager + 0x908] = other; CHECK(!Hover::Find(root, read, known, true).item);   // two: no guess
        memory[cell + 0x4E0] = 0x700200; memory[manager + 0x908] = 0; CHECK(!Hover::Find(root, read, known, true).item);   // not on the screen
    }
    {   // the controller's buttons
        Pad p; const uint32_t left = XINPUT_GAMEPAD_LEFT_THUMB, both = left | XINPUT_GAMEPAD_RIGHT_THUMB; CHECK(Pad::kDefault == left); CHECK(Pad::Name(both) == "L3 + R3" && Pad::Name(XINPUT_GAMEPAD_BACK | Pad::kLeftTrigger) == "View + LT");
        CHECK(!p.Pressed(left, both) && p.Pressed(both, both) && !p.Pressed(both, both) && !p.Pressed(left, both) && p.Pressed(both | XINPUT_GAMEPAD_A, both) && !p.Pressed(both, 0));
        p.Choose(); CHECK(!p.Chosen(left) && !p.Chosen(0) && !p.Chosen(XINPUT_GAMEPAD_LEFT_SHOULDER) && !p.Chosen(XINPUT_GAMEPAD_LEFT_SHOULDER | XINPUT_GAMEPAD_Y) && !p.Chosen(XINPUT_GAMEPAD_Y) && p.Chosen(0) == (XINPUT_GAMEPAD_LEFT_SHOULDER | XINPUT_GAMEPAD_Y));
        p.Read();
    }
    // The player's own search: also with the background off, before the queue, over its share, and patient at a limit
    {
        std::filesystem::remove_all(dir); searches = fetches = fail = 0; empty = false; now += 100000;
        Service sv(dir, argv[3], site, clock); sv.SetRates({ rate.begin(), rate.end() }); Settings off; off.enabled = false; sv.Configure(off);
        CHECK(!sv.Form(ring, 10)); run(sv, 5); CHECK(sv.Form(ring, 10).has_value()); CHECK(searches == 0);
        sv.Check(ComposeCheck(*sv.Form(ring, 10), "any")); CHECK(sv.Checked().state == CheckResult::Waiting); run(sv, 5);
        const CheckResult r = sv.Checked(); CHECK(r.state == CheckResult::Done && r.offers.size() == 2 && r.offers[0].amount == 2 && r.offers[0].account == "x" && r.worth && searches == 1 && Has(r.address, "/trade2/search/poe2/Test%20League/q"));
        empty = true; sv.Check("{}"); run(sv, 30); CHECK(sv.Checked().state == CheckResult::Done && sv.Checked().offers.empty()); empty = false;
        fail = 1; sv.Check("{}"); run(sv, 10); CHECK(sv.Checked().state == CheckResult::Failed && sv.Checked().status == 0); fail = 0; run(sv, 60);
        fail = 429; const int before = searches; sv.Check("{}"); run(sv, 20); CHECK(sv.Checked().state == CheckResult::Waiting && sv.Checked().readyAt >= now && searches == before + 1);
        fail = 0; run(sv, 130); CHECK(sv.Checked().state == CheckResult::Done && searches == before + 2);
        sv.Check("{}"); sv.DropCheck(); run(sv, 30); CHECK(sv.Checked().state == CheckResult::None && searches == before + 2);
        // Nobody sells one with the empty prefixes: the same without them, once, and it is told
        noneFree = true; { Item g = ring; g.prefixes = 1; g.suffixes = 3; run(sv, 30); int at = searches; const CheckForm f = *sv.Form(g, 10); const std::string with = ComposeCheck(f, "any"), plain = ComposeCheck(f, "any", false); CHECK(Has(with, "empty_prefix") && !Has(plain, "empty_"));
          sv.Check(with, plain); run(sv, 30); CHECK(sv.Checked().state == CheckResult::Done && sv.Checked().noFree && sv.Checked().offers.size() == 2 && searches == at + 2 && lastBody == plain); run(sv, 30); CHECK(searches == at + 2);
          at = searches; empty = true; sv.Check(with, plain); run(sv, 30); CHECK(sv.Checked().state == CheckResult::Done && sv.Checked().noFree && sv.Checked().offers.empty() && searches == at + 2);
          at = searches; sv.Check(plain, plain); run(sv, 30); CHECK(sv.Checked().state == CheckResult::Done && !sv.Checked().noFree && searches == at + 1); empty = false;   // no such option in it: no second search
          noneFree = false; at = searches; sv.Check(with, plain); run(sv, 30); CHECK(!sv.Checked().noFree && searches == at + 1 && lastBody == with); noneFree = true;
          run(sv, 300); at = searches; during = [&] { during = {}; fail = 429; }; sv.Check(with, plain); run(sv, 5); during = {}; fail = 0; run(sv, 200); CHECK(sv.Checked().noFree && sv.Checked().offers.size() == 2 && searches == at + 3);   // told to wait: the retry still comes
          during = [&] { during = {}; sv.DropCheck(); }; at = searches; sv.Check(with, plain); run(sv, 30); CHECK(sv.Checked().state == CheckResult::None && searches == at + 1);
          // By itself, with F5 and in a scan: the same retry, kept with the price
          run(sv, 300); const auto rare = std::make_shared<Item>(g); const uint64_t k = ItemKey(g); at = searches; CHECK(sv.First(k, rare)); run(sv, 60); const Price p = sv.Known(k); CHECK(p.state == State::Priced && p.noFree && !p.atLeast && searches == at + 2 && !Has(lastBody, "empty_"));
          Cache c; c.Put(k, p); Cache d; CHECK(d.Load(c.Save("L"), "L") && d.Find(k) && d.Find(k)->noFree && d.Find(k)->chaos == p.chaos);
          noneFree = false; g.itemLevel = 77; at = searches; CHECK(sv.First(ItemKey(g), std::make_shared<Item>(g))); run(sv, 60); CHECK(sv.Known(ItemKey(g)).state == State::Priced && !sv.Known(ItemKey(g)).noFree && searches == at + 1 && Has(lastBody, "empty_prefix"));
        } noneFree = false; run(sv, 300);
        during = [&] { during = {}; sv.Check("{\"second\":1}"); }; sv.Check("{}"); run(sv, 30); CHECK(sv.Checked().state == CheckResult::Done && lastBody == "{\"second\":1}");
        Settings on; sv.Configure(on); for (int i = 0; i < 60; ++i) { Item one = ring; one.itemLevel = i; sv.Look(ItemKey(one), std::make_shared<Item>(one), Place::Stash); }
        run(sv, 240); const int used = searches; sv.Check("{\"mine\":1}"); run(sv, 20); CHECK(sv.Checked().state == CheckResult::Done && searches > used);
    }
    { Service sv(dir, argv[3]); Settings off; off.enabled = false; sv.Configure(off); sv.Start(); const auto a = GetTickCount64(); sv.Stop(); CHECK(GetTickCount64() - a < 1000); }
    {   // the stash tabs, known by what they hold
        Tabs t; const auto none = [](uint64_t) { return 0.f; };
        const auto tab = [](uint64_t from, int n, uint64_t at, float chaos) { std::vector<Kept> v; for (int i = 0; i < n; ++i) v.push_back({ from + i, 7, 0, at ? at + i : 0, 2, chaos }); return v; };
        t.See(tab(100, 10, 1000, 1), 165); CHECK(t.Count() == 1 && t.Worth(none) == 20);
        t.See(tab(100, 10, 1000, 1), 165); CHECK(t.Count() == 1);                            // read again
        t.See(tab(200, 5, 2000, 3), 166); CHECK(t.Count() == 2 && t.Worth(none) == 50);      // another tab
        t.See(tab(100, 1, 1000, 1), 165); CHECK(t.Count() == 2 && t.Worth(none) == 32);      // emptied while open
        t.See({}, 165); t.See({}, 165); CHECK(t.Count() == 2); t.See({}, 165); CHECK(t.Count() == 1 && t.Worth(none) == 30);
        t.See(tab(100, 10, 1000, 1), 165); t.Close(); for (int i = 0; i < 9; ++i) t.See({}, 165); CHECK(t.Count() == 2);   // not loaded yet: it still counts
        t.See(tab(100, 9, 3000, 1), 170); CHECK(t.Count() == 2 && t.Worth(none) == 48);      // after a restart: other numbers, elsewhere in memory
        t.See(tab(200, 5, 2000, 3), 166); CHECK(t.Count() == 2);
        t.See(tab(700, 4, 9000, 1), 166); CHECK(t.Count() == 2 && t.Worth(none) == 26);      // all of it replaced: still that tab
        t.See(tab(200, 5, 2000, 3), 166); CHECK(t.Count() == 2 && t.Worth(none) == 48);
        t.See(tab(200, 5, 2000, 3), 171); CHECK(t.Count() == 3); for (int i = 0; i < 3; ++i) t.See({}, 171); CHECK(t.Count() == 2);   // two alike, both there
        t.See(tab(100, 9, 3000, 1)); CHECK(t.Count() == 2 && t.Worth(none) == 48);           // no number: by its items
        t.See(tab(100, 1, 3000, 1), 170); for (int i = 0; i < 3; ++i) t.See({}, 170); CHECK(t.Count() == 1 && t.Worth(none) == 30); t.Close();
        { Tabs n; n.See(tab(100, 10, 1000, 1), 165); n.See(tab(200, 5, 2000, 3), 166); n.Close();   // after a login the numbers begin anew, in the order of opening
          n.See(tab(200, 5, 4000, 3), 165); CHECK(n.Count() == 2 && n.Worth(none) == 50); n.See(tab(500, 3, 5000, 1), 166); CHECK(n.Count() == 3 && n.Worth(none) == 56); n.See(tab(100, 10, 6000, 1), 167); CHECK(n.Count() == 3 && n.Worth(none) == 56); }
        auto twin = tab(200, 5, 5000, 3); for (Kept& k : twin) k.rolls = 8; t.See(twin); CHECK(t.Count() == 2);   // the same bases in the same cells, other rolls
        t.See(tab(900, 0, 0, 0)); CHECK(t.Count() == 2);                                     // an empty tab
        t.Close(); t.See(tab(200, 5, 5000, 3)); CHECK(t.Count() == 2);
        auto look = tab(400, 2, 6000, 0); look[0].key = 11; t.Close(); t.See(look); CHECK(t.Worth(none) == 60 && t.Worth([](uint64_t k) { return k == 11 ? 4.f : 0.f; }) == 68 && t.Worth(none) == 68);   // priced later, and kept
        t.See(look); CHECK(t.Worth(none) == 68);
        const auto file = dir / "tabs.json"; std::filesystem::create_directories(dir); t.Save(file); Tabs again; again.Load(file); CHECK(again.Count() == 3 && again.Worth(none) == 68);
        look = tab(400, 2, 8000, 0); again.See(look); CHECK(again.Count() == 3); again.Clear(); CHECK(again.Count() == 0 && again.Worth(none) == 0);
    }
    std::filesystem::remove_all(dir);
    std::printf("%d checks, %d failed\n", g_all, g_bad);
    return g_bad != 0;
}

catch (const std::exception& e) { std::printf("stopped: %s\n", e.what()); return 3; }
