// The price check window's search: every modifier of one item as a row the player can tick and bound, and the
// trade search made of the ticked ones. No game, no network: covered by tests/.
#pragma once

#include "Core.h"

namespace Market {

struct CheckRow {
    std::string id, text;            // the site's name of it, and what the player reads
    double value = 0;                // the item's own
    std::optional<double> min, max;
    bool on = false, valued = false;
    int weight = 0;
    enum Kind { Property, Total, Mod, Implicit, Enchant, Free } kind = Mod;   // Free: empty prefixes or suffixes
    std::vector<std::string> sum = {};   // not one stat of the site but these added up
    DamageLines parts = {};              // what the item has of them
    double width = -1;                   // of a unique: from its lowest to its highest roll
    bool less = false;                   // the less, the better: it has a most
    bool unknown = false;                // the item could not be read for it: `value` says nothing
    bool choice = false;                 // which one it is, not how much: `value` is the seed of a timeless jewel
    bool Searchable() const { return !id.empty(); }   // else only shown: the site has no such modifier
};

struct CheckForm {
    Item item;
    std::string category;
    std::vector<CheckRow> rows;
    bool sameBase = true, canWiden = false;   // widen: any base of the same kind
    bool noCorrupted = true;
    bool unidentified = false;                // only among unidentified ones: offered for such an item
    bool free = true, sockets = false;        // suggested too: its empty prefixes and suffixes, its rune sockets
    int missing = 0;                          // how many of the ticked modifiers a listing may lack
    int Mods() const { return static_cast<int>(std::count_if(rows.begin(), rows.end(), [](const CheckRow& r) { return r.on && r.kind != CheckRow::Property && r.kind != CheckRow::Free; })); }
};

// Suggested: what sets the price, a little below the item's rolls. Exact: every modifier as it is. Base: none.
enum class Pick { Suggested, Exact, Base };

inline void Tick(CheckForm& f, Pick pick, double percentBelow) {

    int free = 6;   // the site refuses a search with too many without a login
    for (const CheckRow& r : f.rows) if (!r.sum.empty()) free = 3;   // a total takes the room of several
    std::vector<CheckRow*> order;
    const bool craftable = f.free && !f.item.corrupted && !f.item.mirrored;   // else nothing can be added to it any more
    for (CheckRow& r : f.rows) {
        if (r.kind == CheckRow::Free) {   // of one that has none: the least worth asking for, when the player ticks it
            r.on = pick != Pick::Base && craftable && r.value > 0;
            r.min = (std::max)(1.0, r.value); r.max.reset();
            free -= r.on;
            continue;
        }
        r.on = false; r.max.reset(); r.min.reset();
        if (!r.Searchable()) continue;
        if (r.choice && r.valued) { if (pick == Pick::Exact) r.min = r.max = r.value; }   // no seed is better than another
        else if (r.valued) (r.less ? r.max : r.min) = pick == Pick::Exact ? r.value : r.width >= 0 ? RollBound(r.value, r.width, percentBelow, r.less) : r.less ? r.value : Below(r.value, percentBelow);
        if (r.id == "ilvl") { r.on = f.item.crafting || (!f.item.identified && f.item.byLevel) || (pick == Pick::Base && f.item.byLevel); r.min = (std::min)(r.value, 82.0); }
        else if (r.id == "rune_sockets") { r.min = (std::max)(1.0, r.value); r.on = f.sockets && pick != Pick::Base && r.value > 0; }
        else if (r.id == "lvl") r.min = r.value;
        else if (r.id == kUnrevealed) { r.min = r.value; r.on = pick == Pick::Exact || (pick == Pick::Suggested && f.item.rarity == Rarity::Unique); }
        else order.push_back(&r);
    }
    f.missing = 0;
    if (pick == Pick::Base) return;
    std::stable_sort(order.begin(), order.end(), [](const CheckRow* a, const CheckRow* b) { return a->weight > b->weight; });
    for (CheckRow* r : order) {
        if (r->kind == CheckRow::Property) { r->on = r->weight >= 3; continue; }
        if (pick == Pick::Exact) { r->on = r->kind != CheckRow::Total && r->kind != CheckRow::Implicit; continue; }
        if (f.item.rarity == Rarity::Other || (r->kind == CheckRow::Implicit && f.item.rarity != Rarity::Unique) || r->kind == CheckRow::Enchant) continue;
        if (r->weight < 2 || free == 0) continue;
        r->on = true; --free;
    }
    // All that is ticked, as every other copy of a unique has the same modifiers. Where only the choice differs, hardly any has the same three.
    const auto choices = std::count_if(f.rows.begin(), f.rows.end(), [](const CheckRow& r) { return r.on && r.choice; });
    if (pick == Pick::Suggested && (f.item.rarity == Rarity::Unique ? choices > 2 : f.Mods() > 3)) f.missing = 1;

}

inline CheckForm MakeForm(const Item& item, const std::string& category, const StatTable& table, const Weapon* base, double percentBelow, bool freeSlots = true, bool runeSockets = false) {
    CheckForm f;
    f.free = freeSlots; f.sockets = runeSockets;
    f.item = item; f.category = category;
    const bool gear = IsGear(category);
    f.unidentified = !item.identified;
    f.canWiden = gear && item.identified && (item.rarity == Rarity::Rare || item.rarity == Rarity::Magic);
    f.sameBase = !f.canWiden;
    f.noCorrupted = !item.corrupted && item.rarity != Rarity::Other;
    const auto property = [&](const char* id, const char* text, double value, int weight) {
        if (value > 0) f.rows.push_back({ id, text, value, {}, {}, false, true, weight, CheckRow::Property });
    };
    std::array<double, 3> flat{}, increased{};
    double addedPhysical = 0, morePhysical = 0, addedElemental = 0, faster = 0, elemental = 0, life = 0;
    DamageLines extraDamage;
    double damageSum = 0;
    int resistances = 0;
    const bool weapon = category.starts_with("weapon") && base && item.identified, body = category.starts_with("armour") && item.defences[0] + item.defences[1] + item.defences[2] > 0;
    static const std::map<std::string, int> resist = { { "#% to Fire Resistance", 1 }, { "#% to Cold Resistance", 1 }, { "#% to Lightning Resistance", 1 }, { "#% to all Elemental Resistances", 3 } };
    std::vector<CheckRow> mods;
    const bool named = NamesOnly(item, category, table);
    const bool unique = item.rarity == Rarity::Unique;   // compared with the others of its name line by line
    for (const Stat& s : item.stats) {
        const auto e = table.Find(s, item.base);
        const auto kind = s.enchant ? CheckRow::Enchant : s.implicit ? CheckRow::Implicit : CheckRow::Mod;
        if (!e) {   // the site can not be asked for it: shown all the same
            if (!s.text.empty()) mods.push_back({ "", StripMarkup(s.text), 0, {}, {}, false, false, 0, kind });
            continue;
        }
        const auto v = unique ? RollValue(s, e->text) : StatValue(s, e->text);
        // Of a choice the program tells only a number: the site has its name.
        std::string shown = e->choice || s.text.empty() ? StripMarkup(e->text) : StripMarkup(s.text);
        if (e->choice && s.key == kTimeless && v) shown = Replace(shown, "#", std::to_string(std::lround(*v)));
        CheckRow r{ e->id, shown, v.value_or(0), {}, {}, false, v.has_value(), StatWeight(e->text), kind };
        r.choice = e->choice;
        if (IsModItem(category) && !RolledUnique(item.name)) r.weight = (std::max)(r.weight, 2);
        if (item.rarity == Rarity::Unique) r.weight = !IsRoll(s) ? 0 : e->choice ? 3 : named ? 0 : !v ? (s.drawn ? 3 : 0) : Has(e->text, "Charm Slot") ? 4 : RolledUnique(item.name) ? r.weight : (std::max)(r.weight, 2);
        if (unique) { r.width = e->choice ? -1 : s.width; r.less = LessIsMore(e->text); }
        else if (v && *v < 0) r.weight = 0;
        bool counted = false;   // part of a sum buyers ask for
        if (v && !s.implicit && !s.enchant && s.key.starts_with("local_")) {
            const bool adds = e->text.starts_with("Adds # to # ");
            if (weapon) {
                if (e->text.starts_with("#% increased Physical Damage")) { morePhysical += *v; counted = true; }
                else if (e->text.starts_with("#% increased Attack Speed")) { faster += *v; counted = true; }
                else if (adds && Has(e->text, "Physical")) { addedPhysical += *v; counted = true; }
                else if (adds && (Has(e->text, "Fire") || Has(e->text, "Cold") || Has(e->text, "Lightning"))) { addedElemental += *v; counted = true; }
            } else if (body) {
                static constexpr std::string_view kinds[] = { "Armour", "Evasion", "Energy Shield" };
                const bool percent = e->text.starts_with("#% increased ");
                for (size_t i = 0; i < 3 && (percent || e->text.starts_with("# to ")); ++i) if (Has(e->text, kinds[i])) { (percent ? increased : flat)[i] += *v; counted = true; }
            }
        }
        if (unique) counted = false;
        if (v && gear && !unique) {
            if (const auto one = resist.find(e->text); one != resist.end()) { elemental += one->second * *v; if (!s.implicit) { ++resistances; counted = true; } }
            else if (e->text == "# to maximum Life") { life += *v; if (!s.implicit) counted = true; }
        }
        if (v && *v > 0 && category == "jewel" && r.kind == CheckRow::Mod && IsExtraDamage(e->text)) { extraDamage.Add(*v); damageSum += *v; counted = true; }
        if (counted) r.weight = 0;
        // Two modifiers of the same stat are one to the site.
        const auto same = std::find_if(mods.begin(), mods.end(), [&](const CheckRow& m) { return m.id == r.id; });
        if (same != mods.end() && same->valued && r.valued && !r.choice) {
            same->value += r.value;
            same->weight = (std::max)(same->weight, r.weight);
            char n[32]; std::snprintf(n, sizeof(n), "%g", same->value);
            if (const std::string t = StripMarkup(e->text); std::count(t.begin(), t.end(), '#') == 1) same->text = Replace(t, "#", n);
            continue;
        }
        if (same != mods.end() && !r.valued && same->text != r.text) { r.id.clear(); r.weight = 0; }   // another text of the same stat: shown
        if (same == mods.end() || !r.Searchable()) mods.push_back(std::move(r));
    }
    if (weapon) {
        const double speed = 1000 / base->attackMs * (1 + faster / 100);
        // The site counts the physical damage with 20% quality.
        const double physical = ((base->low + base->high) / 2 + addedPhysical) * (1 + morePhysical / 100) * 1.2 * speed, elements = addedElemental * speed;
        const bool hits = addedPhysical + morePhysical + addedElemental > 0 && item.rarity != Rarity::Unique;
        property("dps", "Total damage per second", std::floor(physical + elements), hits ? 3 : 0);
        property("pdps", "Physical damage per second", std::floor(physical), hits && physical >= elements ? 3 : 0);
        property("edps", "Elemental damage per second", std::floor(elements), hits && elements > physical ? 3 : 0);
        property("aps", "Attacks per second", std::floor(speed * 100) / 100, 0);
    }
    if (body) {
        static constexpr const char* ids[] = { "ar", "ev", "es" };
        static constexpr const char* names[] = { "Armour", "Evasion", "Energy Shield" };
        for (size_t i = 0; i < 3; ++i) if (item.defences[i] > 0)
            property(ids[i], names[i], std::floor((item.defences[i] + flat[i]) * (1 + increased[i] / 100) * 1.2), item.rarity == Rarity::Rare || item.rarity == Rarity::Magic ? 3 : 0);
    }
    if (item.sockets > 0 || category.starts_with("weapon") || (category.starts_with("armour") && category != "armour.quiver")) {
        f.rows.push_back({ "rune_sockets", "Rune sockets", static_cast<double>(item.sockets), {}, {}, false, true, 0, CheckRow::Property });
        f.rows.back().unknown = !item.socketsKnown && item.sockets == 0;
    }
    if (item.rarity != Rarity::Other) property("ilvl", "Item level", item.itemLevel, 0);
    if (gear || category == "jewel") property("lvl", "Required level", item.requiredLevel, 0);
    if (resistances) f.rows.push_back({ "pseudo.pseudo_total_elemental_resistance", "Total elemental resistance", elemental, {}, {}, false, true, 2, CheckRow::Total });
    if (life > 0) f.rows.push_back({ "pseudo.pseudo_total_life", "Total maximum life", life, {}, {}, false, true, 2, CheckRow::Total });
    if (extraDamage.count > 0) f.rows.push_back({ "sum", "Total extra fire, cold, lightning and chaos damage", damageSum, {}, {}, false, true, 3, CheckRow::Total, ExtraDamageIds(table), extraDamage });
    if (item.unrevealed > 0) f.rows.push_back({ kUnrevealed, "Unrevealed modifiers", static_cast<double>(item.unrevealed), {}, {}, false, true, 0, CheckRow::Total });
    f.rows.insert(f.rows.end(), mods.begin(), mods.end());
    if ((gear || category == "jewel") && (item.rarity == Rarity::Rare || item.rarity == Rarity::Magic) && !item.crafting && item.identified) {
        const auto open = OpenSlots(item, category);
        for (const bool prefix : { true, false }) {
            f.rows.push_back({ prefix ? kEmptyPrefixes : kEmptySuffixes, prefix ? "Empty prefixes" : "Empty suffixes", static_cast<double>(!open ? 0 : prefix ? open->prefixes : open->suffixes), {}, {}, false, true, 0, CheckRow::Free });
            f.rows.back().unknown = !open;
        }
    }
    Tick(f, Pick::Suggested, percentBelow);
    return f;
}

// `free` off: without the ticked empty prefixes and suffixes, for when nobody sells one with them.
inline std::string ComposeCheck(const CheckForm& f, const std::string& status, bool free = true) {
    const Item& item = f.item;
    json q, filters = json::object();
    q["status"]["option"] = status;
    if (item.rarity == Rarity::Unique && !item.name.empty()) q["name"] = item.name;
    if (f.sameBase || !f.canWiden) { if (item.rarity != Rarity::Unique || !f.category.empty()) q["type"] = item.base; }
    else filters["type_filters"]["filters"]["category"]["option"] = f.category;
    static constexpr const char* rarities[] = { "normal", "magic", "nonunique", "unique" };
    if (item.rarity != Rarity::Other) filters["type_filters"]["filters"]["rarity"]["option"] = item.rarity == Rarity::Rare && (IsModItem(f.category) || f.unidentified) ? "rare" : rarities[static_cast<size_t>(item.rarity)];
    if (f.noCorrupted) filters["misc_filters"]["filters"]["corrupted"]["option"] = "false";
    if (item.mirrored) filters["misc_filters"]["filters"]["mirrored"]["option"] = "true";
    if (f.unidentified) filters["misc_filters"]["filters"]["identified"]["option"] = "false";
    filters["trade_filters"]["filters"]["collapse"]["option"] = "true";
    json list = json::array(), sums = json::array(), empty = json::array(), none = json::array();
    for (const CheckRow& r : f.rows) {
        if (!r.on) continue;
        json value = json::object();
        if (r.min) value["min"] = *r.min;
        if (r.max) value["max"] = *r.max;
        if (r.kind == CheckRow::Property) {
            if (value.empty()) continue;
            const char* group = r.id == "ilvl" ? "type_filters" : r.id == "lvl" ? "req_filters" : "equipment_filters";
            filters[group]["filters"][r.id] = value;
        } else if (r.kind == CheckRow::Free) {
            // The site has no number for an item without any: "none at all" is asked for as not having it.
            if (free && r.max && *r.max < 1) none.push_back({ { "id", r.id } });
            else if (free && (r.max || (r.min && *r.min > 0))) empty.push_back({ { "id", r.id }, { "value", value } });
        } else if (!r.sum.empty()) {
            // The total shared out over the modifiers as the item has it.
            const auto share = [&](const std::optional<double>& total, double of) { return total && r.value > 0 ? std::optional<double>(std::round(of * *total / r.value)) : std::nullopt; };
            sums.push_back(AnyOf(r.sum, share(r.min, r.parts.low), share(r.max, r.parts.high), r.parts.count));
            if (r.parts.count > 1 && r.min) sums.push_back(AnyOf(r.sum, share(r.min, r.parts.high), {}, 1));
        } else {
            json e{ { "id", r.id } };
            if (!value.empty()) e["value"] = value;
            list.push_back(std::move(e));
        }
    }
    q["filters"] = filters;
    const int need = static_cast<int>(list.size()) - f.missing;
    if (f.missing > 0 && need > 0) q["stats"] = json::array({ json{ { "type", "count" }, { "filters", list }, { "value", { { "min", need } } } } });
    else q["stats"] = json::array({ json{ { "type", "and" }, { "filters", f.missing > 0 ? json::array() : list } } });
    // Never among those a listing may lack.
    if (!empty.empty()) q["stats"].push_back(json{ { "type", "and" }, { "filters", empty } });
    if (!none.empty()) q["stats"].push_back(json{ { "type", "not" }, { "filters", none } });
    for (json& g : sums) q["stats"].push_back(std::move(g));
    return json{ { "query", q }, { "sort", { { "price", "asc" } } } }.dump(-1, ' ', false, json::error_handler_t::replace);
}

// One seller's offer in the window's list.
struct Offer { double amount = 0; std::string currency, account; float chaos = 0; int itemLevel = 0; int64_t listed = 0; };

// "2026-12-25T10:20:30Z" as unix seconds, 0 for anything else.
inline int64_t ReadTime(const std::string& s) {
    int y, mo, d, h, mi, sec;
    if (std::sscanf(s.c_str(), "%d-%d-%dT%d:%d:%d", &y, &mo, &d, &h, &mi, &sec) != 6 || mo < 1 || mo > 12) return 0;
    y -= mo <= 2;   // days from the civil date
    const int64_t era = (y >= 0 ? y : y - 399) / 400, yoe = y - era * 400, doy = (153 * (mo + (mo > 2 ? -3 : 9)) + 2) / 5 + d - 1, doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return (era * 146097 + doe - 719468) * 86400 + h * 3600 + mi * 60 + sec;
}

}  // namespace Market
