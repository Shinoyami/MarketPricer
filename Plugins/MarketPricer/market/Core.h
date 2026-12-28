// The market engine without the game and the network: what an item is, the trade search for it, the price
// from the listings, the request limits and the price cache. Everything here is covered by tests/.
#pragma once

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <fstream>
#include <map>
#include <numeric>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include <nlohmann/json.hpp>

namespace Market {

using nlohmann::json;

// ---- Trade stat ids ---------------------------------------------------------------------------------
// The trade site names a stat "explicit.stat_<n>", n being two rounds of MurmurHash2 over the game's own stat
// keys. An item's stat key therefore gives the id directly, in every game language.
inline uint32_t Murmur2(const void* data, size_t len, uint32_t seed) {
    constexpr uint32_t m = 0x5bd1e995;
    const auto* p = static_cast<const unsigned char*>(data);
    uint32_t h = seed ^ static_cast<uint32_t>(len);
    for (; len >= 4; p += 4, len -= 4) {
        uint32_t k = p[0] | (p[1] << 8) | (p[2] << 16) | (static_cast<uint32_t>(p[3]) << 24);
        k *= m; k ^= k >> 24; k *= m;
        h *= m; h ^= k;
    }
    if (len >= 3) h ^= static_cast<uint32_t>(p[2]) << 16;
    if (len >= 2) h ^= static_cast<uint32_t>(p[1]) << 8;
    if (len >= 1) { h ^= p[0]; h *= m; }
    h ^= h >> 13; h *= m; h ^= h >> 15;
    return h;
}

inline uint32_t StatHash(const std::vector<std::string>& keys) {
    std::string packed;
    for (const std::string& key : keys) {
        const uint32_t h = Murmur2(key.data(), key.size(), 0xC58F1A7Bu);
        for (int i = 0; i < 4; ++i) packed.push_back(static_cast<char>((h >> (8 * i)) & 0xFF));
    }
    return Murmur2(packed.data(), packed.size(), 0x02312233u);
}

// ---- Text -------------------------------------------------------------------------------------------
inline bool Has(std::string_view text, std::string_view part) { return text.find(part) != std::string_view::npos; }

// "[ItemRarity|Rarity of Items]" -> "Rarity of Items", "[Fire]" -> "Fire".
inline std::string StripMarkup(std::string_view s) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] != '[') { out += s[i]; continue; }
        const size_t end = s.find(']', i);
        if (end == std::string_view::npos) { out += s[i]; continue; }
        const std::string_view inner = s.substr(i + 1, end - i - 1);
        const size_t bar = inner.rfind('|');
        out += bar == std::string_view::npos ? inner : inner.substr(bar + 1);
        i = end;
    }
    return out;
}

// "+74 to maximum Life" -> "# to maximum Life" and { 74 }.
inline std::string Template(std::string_view raw, std::vector<double>* numbers = nullptr) {
    const std::string s = StripMarkup(raw);
    std::string out;
    for (size_t i = 0; i < s.size();) {
        const auto digit = [&](size_t at) { return at < s.size() && std::isdigit(static_cast<unsigned char>(s[at])); };
        const bool sign = (s[i] == '+' || s[i] == '-') && digit(i + 1);
        if (!sign && !digit(i)) { out += s[i++]; continue; }
        size_t end = i + (sign ? 1 : 0);
        while (digit(end)) ++end;
        if (end < s.size() && s[end] == '.' && digit(end + 1)) { ++end; while (digit(end)) ++end; }
        if (numbers) numbers->push_back(std::strtod(s.substr(i, end - i).c_str(), nullptr));
        out += '#';
        i = end;
    }
    return out;
}

inline std::string Replace(std::string s, std::string_view from, std::string_view to) {
    for (size_t at = 0; (at = s.find(from, at)) != std::string::npos; at += to.size()) s.replace(at, from.size(), to);
    return s;
}

// ---- The item ---------------------------------------------------------------------------------------
enum class Rarity : int { Normal = 0, Magic = 1, Rare = 2, Unique = 3, Other = 4 };

struct Stat {
    std::string key;            // the game's stat key
    std::string text;           // English text with the rolled values, "" when the host has none
    float v0 = 0, v1 = 0;
    bool implicit = false, enchant = false;
    bool fixed = false;         // of a unique: the same on every copy
    float width = -1;           // of a unique: from its lowest to its highest roll, -1 = not known
    bool drawn = false;         // of a unique: one of several it can have, so having it is what counts
};

struct Item {
    std::string base;           // English base type
    std::string name;           // unique name, only for a unique
    Rarity rarity = Rarity::Other;
    int  itemLevel = 0;
    int  requiredLevel = 0;     // to wear it, 0 when not known
    bool corrupted = false, mirrored = false;
    bool identified = true;     // not: compared with others nobody has identified, `name` may be empty
    std::vector<Stat> stats;
    bool byLevel = false;       // the item level is part of its worth: normal and magic gear and jewels
    bool crafting = false;      // a normal or magic base, priced as something to craft on
    bool all = false;           // searched whatever it is: no rule skips it
    bool listed = false;        // the price list has a price for its name
    int  prefixes = -1, suffixes = -1;   // how many it has; -1 = not known
    int  unrevealed = 0;        // desecrated modifiers the Well of Souls has yet to reveal
    int  sockets = 0;           // rune sockets, 0 also when not known
    bool socketsKnown = true;
    std::array<int, 3> defences{};   // the base's own armour, evasion and energy shield
};

// The lines a unique can have or not, by its name: "Name<tab>Line" of data/drawn.txt.
class DrawnTable {
public:
    void Load(std::istream& in) {
        for (std::string line; std::getline(in, line);) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            const size_t tab = line.find('\t');
            if (line.empty() || line[0] == '#' || tab == std::string::npos) continue;
            auto& of = m_lines[line.substr(0, tab)];
            const std::string text = Replace(line.substr(tab + 1), "\\n", "\n");
            of.insert(Shape(text));
            std::stringstream each(text);   // the game may tell each line by itself
            for (std::string one; std::getline(each, one);) of.insert(Shape(one));
            for (const char* kind : { "Small", "Notable" })
                if (const std::string start = std::string(kind) + " Passive Skills in Radius also grant "; text.starts_with(start)) of.insert(Shape(text.substr(start.size())));
        }
    }
    void Mark(Item& item) const {
        const auto of = item.rarity == Rarity::Unique ? m_lines.find(item.name) : m_lines.end();
        if (of == m_lines.end()) return;
        for (Stat& s : item.stats)
            if (s.fixed && !s.enchant && !s.text.empty() && of->second.count(Shape(s.text))) { s.fixed = false; s.drawn = true; s.width = 0; }
    }
    size_t Size() const { return m_lines.size(); }
private:
    static std::string Shape(const std::string& text) { return Replace(Replace(Template(text), "+#", "#"), "-#", "#"); }
    std::map<std::string, std::set<std::string>> m_lines;
};

// Two items with the same key are worth the same: the key holds what the item is, never where it lies. An item
// keeps its price when it moves to the stash, and a changed item gets a new one.
// A unique whose modifiers are drawn from a large pool: its name says little about its worth.
inline bool RolledUnique(std::string_view name) { return name == "Heart of the Well"; }

// What sets this copy of a unique apart from the others of its name: also what its base rolled, as the charm slots of a belt.
inline bool IsRoll(const Stat& s) { return !s.enchant && !s.fixed; }
inline bool HasRolls(const Item& item) { return std::any_of(item.stats.begin(), item.stats.end(), IsRoll); }

inline uint64_t ItemKey(const Item& item) {
    std::vector<std::string> parts;
    for (const Stat& s : item.stats) {
        if (item.rarity == Rarity::Unique && !IsRoll(s)) continue;
        char v[64];
        // A passive's number has five digits: rounded, two different ones would be the same item.
        std::snprintf(v, sizeof(v), std::fabs(s.v0) >= 10000 ? "|%.9g|%.4g|%d" : "|%.4g|%.4g|%d", s.v0, s.v1, s.implicit ? 1 : 0);
        parts.push_back(s.key + v);
    }
    std::sort(parts.begin(), parts.end());
    std::string all = item.base + '\n' + item.name + '\n' + std::to_string(static_cast<int>(item.rarity)) +
                      (item.corrupted ? "c" : "") + (item.mirrored ? "m" : "") + (item.identified ? "" : "u");
    if (item.byLevel || item.rarity == Rarity::Rare) all += "\nilvl" + std::to_string((std::min)(item.itemLevel, 82));
    if (item.unrevealed > 0) all += "\nunrevealed" + std::to_string(item.unrevealed);
    if (item.sockets > 0) all += "\nsockets" + std::to_string(item.sockets);
    for (const std::string& p : parts) all += '\n' + p;
    if (item.rarity == Rarity::Unique && !parts.empty()) all += "\n3";   // 0.6.4 looked less closely
    uint64_t h = 1469598103934665603ull;
    for (const unsigned char c : all) { h ^= c; h *= 1099511628211ull; }
    return h ? h : 1;
}

inline constexpr const char* kUnrevealed = "pseudo.pseudo_number_of_unrevealed_mods";
// By the modifier's id or first stat: such a one has no text. Not "UniqueWatcherVeiled...", which are ordinary modifiers.
inline bool IsUnrevealed(std::string_view id, std::string_view key) {
    return Has(id, "VeiledPrefix") || Has(id, "VeiledSuffix") || Has(id, "VeiledGrantedSkill") || key == "veiled_mod_type" || key == "veiled_mod_seed" || key == "unveiled_mod_level_range_percent_override_from_essence";
}
inline constexpr const char* kEmptyPrefixes = "pseudo.pseudo_number_of_empty_prefix_mods";
inline constexpr const char* kEmptySuffixes = "pseudo.pseudo_number_of_empty_suffix_mods";

// How many prefixes and suffixes the item has room for, as the site counts them: 3 and 3 on rare gear, 2 and 2 on rare
// jewels, 1 and 1 on magic ones, and what the item itself changes ("-1 Prefix Modifier allowed" of a Gloam Ring).
// Nothing for anything else, and when the item's own modifiers could not all be told apart.
struct FreeSlots { int prefixes = 0, suffixes = 0; };
inline std::optional<FreeSlots> OpenSlots(const Item& item, const std::string& category) {
    const bool gear = category.starts_with("armour") || category.starts_with("weapon") || category.starts_with("accessory");
    if ((!gear && category != "jewel") || (item.rarity != Rarity::Rare && item.rarity != Rarity::Magic) || item.crafting || item.prefixes < 0 || item.suffixes < 0) return std::nullopt;
    const int most = item.rarity == Rarity::Magic ? 1 : gear ? 3 : 2;
    int room[2] = { most, most };
    for (const Stat& s : item.stats) {
        const std::string text = StripMarkup(s.text);
        static constexpr const char* kinds[] = { " Prefix Modifier", " Suffix Modifier" };
        for (int i = 0; i < 2; ++i)
            if (const size_t at = text.find(kinds[i]); at != std::string::npos && Has(text, " allowed")) {
                const size_t start = text.find_last_of(" \n", at - 1);
                room[i] += std::atoi(text.c_str() + (at == 0 || start == std::string::npos ? 0 : start + 1));
            }
    }
    if (item.prefixes > room[0] || item.suffixes > room[1]) return std::nullopt;
    return FreeSlots{ room[0] - item.prefixes, room[1] - item.suffixes };
}

// A timeless jewel: `v0` is the number of its name on the site, `v1` its seed.
inline constexpr const char* kTimeless = "local_unique_jewel_alternate_tree_version";

// The program tells one stat and two values of a modifier. Of one with more lines, data/lines.txt knows the others.
class LineTable {
public:
    struct Line { std::string key, text; int first = -1, second = -1; float width = -1; };
    void Load(std::istream& in) {
        std::vector<Line>* mod = nullptr;
        for (std::string line; std::getline(in, line);) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (line.empty() || line[0] == '#') continue;
            if (line[0] == '=') { mod = &m_mods[line.substr(1)]; continue; }
            std::array<size_t, 4> tab{};
            size_t at = 0;
            for (size_t& t : tab) { t = line.find('\t', at); if (t == std::string::npos) break; at = t + 1; }
            if (!mod || tab[3] == 0 || tab[3] == std::string::npos) continue;
            mod->push_back({ line.substr(0, tab[0]), Replace(line.substr(tab[3] + 1), "\\n", "\n"), std::atoi(line.c_str() + tab[0] + 1), std::atoi(line.c_str() + tab[1] + 1), std::strtof(line.c_str() + tab[2] + 1, nullptr) });
        }
    }
    size_t Size() const { return m_mods.size(); }
    const std::vector<Line>* Find(const std::string& mod) const { const auto it = m_mods.find(mod); return it == m_mods.end() ? nullptr : &it->second; }
    // How many values its lines show.
    static int Needs(const std::vector<Line>& lines) {
        int most = 0;
        for (const Line& l : lines)
            for (size_t at = l.text.find('{'); at != std::string::npos; at = l.text.find('{', at + 1)) most = (std::max)(most, std::atoi(l.text.c_str() + at + 1) + 1);
        return most;
    }
    // "+{1:1} to Accuracy Rating" with the item's values. One that is not known is left as "#".
    static std::string Fill(const Line& l, const std::vector<float>& values) {
        std::string out;
        for (size_t i = 0; i < l.text.size(); ++i) {
            const size_t colon = l.text[i] == '{' ? l.text.find(':', i) : std::string::npos, end = colon == std::string::npos ? colon : l.text.find('}', colon);
            if (end == std::string::npos) { out += l.text[i]; continue; }
            const size_t which = static_cast<size_t>(std::atoi(l.text.c_str() + i + 1));
            i = end;
            if (which >= values.size()) { out += '#'; continue; }
            char n[32];
            std::snprintf(n, sizeof(n), "%.2f", values[which] * std::atof(l.text.c_str() + colon + 1));
            std::string s = n;
            while (s.back() == '0') s.pop_back();
            if (s.back() == '.') s.pop_back();
            if (s == "-0") s = "0";
            if (s[0] == '-' && !out.empty() && out.back() == '+') out.pop_back();
            out += s;
        }
        return out;
    }
    static std::vector<Stat> Expand(const std::vector<Line>& lines, const std::vector<float>& values, bool implicit, bool enchant) {
        std::vector<Stat> out;
        for (const Line& l : lines) {
            const auto value = [&](int i) { return i >= 0 && static_cast<size_t>(i) < values.size() ? values[static_cast<size_t>(i)] : 0.0f; };
            Stat s{ l.key, Fill(l, values), value(l.first), value(l.second), implicit, enchant };
            s.fixed = l.width < 0;
            s.width = l.width;
            out.push_back(std::move(s));
        }
        return out;
    }
private:
    std::unordered_map<std::string, std::vector<Line>> m_mods;
};

// ---- The site's tables ------------------------------------------------------------------------------
class StatTable {
public:
    struct Entry { std::string id, text; bool choice = false; };   // choice: which one it is, not how much

    bool Load(const std::string& body) {
        const json j = json::parse(body, nullptr, false);
        if (!j.is_object() || !j.contains("result") || !j["result"].is_array()) return false;
        std::unordered_map<std::string, std::string> text;
        std::unordered_map<std::string, std::string> byText, choiceByText;
        std::unordered_map<std::string, std::unordered_map<int, std::string>> choices;
        for (const json& group : j["result"]) {
            if (!group.is_object() || !group.contains("entries") || !group["entries"].is_array()) continue;
            for (const json& e : group["entries"]) {
                if (!e.is_object() || !e.contains("id") || !e["id"].is_string() || !e.contains("text") || !e["text"].is_string()) continue;
                const std::string id = e["id"], t = e["text"];
                if (const size_t bar = id.find('|'); bar != std::string::npos) {   // one of the choices a modifier has: "Allocates ..."
                    choices[id.substr(0, bar)].emplace(std::atoi(id.c_str() + bar + 1), t);
                    if (const size_t dot = id.find('.'); dot != std::string::npos) choiceByText.emplace(id.substr(0, dot) + '\n' + Shape(t), id);
                    continue;
                }
                text.emplace(id, t);
                if (const size_t dot = id.find('.'); dot != std::string::npos)
                    byText.emplace(id.substr(0, dot) + '\n' + Shape(t), id);
            }
        }
        if (text.size() < 500) return false;   // an error page or a cut file, never the real list
        m_text = std::move(text);
        m_byText = std::move(byText);
        m_choices = std::move(choices);
        m_choiceByText = std::move(choiceByText);
        return true;
    }
    bool Loaded() const { return !m_text.empty(); }
    size_t Size() const { return m_text.size(); }
    std::string IdOf(const std::string& group, const std::string& text) const {
        const auto it = m_byText.find(group + '\n' + Shape(text));
        return it == m_byText.end() ? std::string() : it->second;
    }

    // As the item of this base has it: what a time-lost jewel gives, its passives give.
    std::optional<Entry> Find(const Stat& s, std::string_view base) const {
        if (base.starts_with("Time-Lost ") && !s.text.empty() && !s.implicit && !s.enchant) {
            const std::string t = Template(s.text);
            const std::string part = t.find("in Radius also grant") == std::string::npos ? " Passive Skills in Radius also grant " : "";
            const bool notable = Has(t, "increased maximum ");   // the few that both kinds can give
            for (const char* kind : { notable ? "Notable" : "Small", notable ? "Small" : "Notable" })
                if (std::string id = IdOf("explicit", part.empty() ? t : kind + part + t); !id.empty()) return Entry{ id, m_text.at(id) };
        }
        return Find(s);
    }
    std::optional<Entry> Find(const Stat& s) const {
        if (auto one = Choice(s)) return one;
        std::vector<std::vector<std::string>> tries{ Keys(s.key) };
        for (const auto& [low, high] : { std::pair{ "minimum", "maximum" }, std::pair{ "_min_", "_max_" } })
            if (Has(s.key, low)) tries.push_back({ s.key, Replace(s.key, low, high) });   // damage from the one to the other
        for (const auto& keys : tries)
            for (const char* group : Groups(s)) {
                const std::string id = std::string(group) + ".stat_" + std::to_string(StatHash(keys));
                if (const auto it = m_text.find(id); it != m_text.end()) return Entry{ id, it->second };
            }
        // A few stats are hashed over keys the game does not hand out: found by their English text.
        if (s.text.empty()) return std::nullopt;
        const std::string t = Shape(s.text);
        const bool local = s.key.rfind("local_", 0) == 0;
        const std::string up = Replace(Replace(t, " reduced ", " increased "), " less ", " more ");   // the site has mostly the one, with a minus
        for (const std::string& want : { local ? t + " (Local)" : t, t, local ? up + " (Local)" : up, up, Has(s.key, "flask") ? up + " (Flask)" : up })
            for (const char* group : Groups(s))
                if (const auto it = m_byText.find(std::string(group) + '\n' + want); it != m_byText.end())
                    return Entry{ it->second, m_text.at(it->second) };
        for (const char* group : Groups(s))
            if (const auto it = m_choiceByText.find(std::string(group) + '\n' + t); it != m_choiceByText.end()) {
                const size_t bar = it->second.find('|');
                const std::string& found = m_choices.at(it->second.substr(0, bar)).at(std::atoi(it->second.c_str() + bar + 1));
                return Entry{ it->second, found, found.find('#') == std::string::npos };   // "+2 to Level of all Spark Skills" has a number too
            }
        return std::nullopt;
    }

private:
    // A text without its numbers, however the site or the game writes them.
    static std::string Shape(const std::string& text) {
        std::string s = Template(text);
        for (const auto& [from, to] : { std::pair{ "+#", "#" }, { "-#", "#" }, { "Charm Slots", "Charm Slot" }, { "uses remaining", "use remaining" }, { "# seconds", "# second" }, { "# metres", "# metre" } }) s = Replace(std::move(s), from, to);
        return s;
    }
    // A modifier whose value says which one it is: a notable, a keystone, an affinity, a size.
    std::optional<Entry> Choice(const Stat& s) const {
        std::string key = s.key;
        if (Has(key, "granted_passive_hash") || Has(key, "grants_notable_hash")) key = "mod_granted_passive_hash";   // the second and third have the first's name on the site
        else if (key == "local_additional_vivisection_random_keystone_index") key = "local_vivisection_random_keystone_index";
        else if (key.starts_with("local_unique_mages_legacy_")) key = "local_unique_mages_legacy_1";
        const std::string hash = key == kTimeless ? "3418580811" : std::to_string(StatHash({ key }));
        for (const char* group : Groups(s)) {
            const std::string id = std::string(group) + ".stat_" + hash;
            const auto all = m_choices.find(id);
            if (all == m_choices.end()) continue;
            const int which = static_cast<int>(std::lround(s.v0));
            if (const auto it = all->second.find(which); it != all->second.end()) return Entry{ id + '|' + std::to_string(which), it->second, true };
        }
        return std::nullopt;
    }
    static std::vector<std::string> Keys(const std::string& key) {   // some are named by several of the game's: "a,b"
        std::vector<std::string> out;
        for (size_t at = 0;;) {
            const size_t comma = key.find(',', at);
            out.push_back(key.substr(at, comma - at));
            if (comma == std::string::npos) return out;
            at = comma + 1;
        }
    }
    static std::vector<const char*> Groups(const Stat& s) {
        if (s.enchant) return { "enchant", "rune" };
        if (s.implicit) return { "implicit" };
        return { "explicit", "desecrated", "fractured", "crafted", "sanctum" };
    }
    std::unordered_map<std::string, std::string> m_text;     // id -> text
    std::unordered_map<std::string, std::string> m_byText;   // group + template -> id
    std::unordered_map<std::string, std::unordered_map<int, std::string>> m_choices;   // id -> number -> text
    std::unordered_map<std::string, std::string> m_choiceByText;   // group + template -> id with its number
};

// What the site can be asked for: its item list. An item it does not know is never searched.
class TypeTable {
public:
    bool Load(const std::string& body) {
        const json j = json::parse(body, nullptr, false);
        if (!j.is_object() || !j.contains("result") || !j["result"].is_array()) return false;
        std::unordered_set<std::string> types, names;
        for (const json& group : j["result"]) {
            if (!group.is_object() || !group.contains("entries") || !group["entries"].is_array()) continue;
            // A gem is worth its level and quality, which its name does not tell.
            if (group.value("id", json("")) == json("gem")) continue;
            for (const json& e : group["entries"]) {
                if (!e.is_object() || !e.contains("type") || !e["type"].is_string()) continue;
                if (e.contains("name") && e["name"].is_string()) names.insert(e["name"].get<std::string>());
                else types.insert(e["type"].get<std::string>());
            }
        }
        if (types.size() < 500) return false;
        m_types = std::move(types);
        m_names = std::move(names);
        return true;
    }
    bool Loaded() const { return !m_types.empty(); }
    bool Knows(const Item& i) const { return i.rarity == Rarity::Unique && i.name.empty() ? !i.identified && m_types.contains(i.base) : i.rarity == Rarity::Unique ? m_names.contains(i.name) : i.rarity != Rarity::Other || m_types.contains(i.base); }
private:
    std::unordered_set<std::string> m_types, m_names;
};

// What a weapon base hits for by itself.
struct Weapon { double low = 0, high = 0, attackMs = 0; };

// Weapon base -> its damage and speed, from data/weapons.txt.
class WeaponTable {
public:
    void Load(std::istream& in) {
        for (std::string line; std::getline(in, line);) {
            const size_t bar = line.find('|');
            Weapon w;
            if (line.empty() || line[0] == '#' || bar == std::string::npos) continue;
            if (std::sscanf(line.c_str() + bar, "|%lf|%lf|%lf", &w.low, &w.high, &w.attackMs) == 3 && w.attackMs > 0) m_weapons[line.substr(0, bar)] = w;
        }
    }
    const Weapon* Find(const std::string& base) const {
        const auto it = m_weapons.find(base);
        return it == m_weapons.end() ? nullptr : &it->second;
    }
private:
    std::unordered_map<std::string, Weapon> m_weapons;
};

// Base type -> trade category ("accessory.ring"), from data/bases.txt.
class BaseTable {
public:
    void Load(std::istream& in) {
        std::string line, category;
        while (std::getline(in, line)) {
            while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
            if (line.empty() || line[0] == '#') continue;
            if (line[0] == '@') category = line.substr(1);
            else if (!category.empty()) m_category[line] = category;
        }
    }
    size_t Size() const { return m_category.size(); }
    std::string Category(const std::string& base) const {
        if (const auto it = m_category.find(base); it != m_category.end()) return it->second;
        // An upgraded or new variant of a known base ("Runemastered Lamellar Mail"): without its first word.
        if (const size_t space = base.find(' '); space != std::string::npos)
            if (const auto it = m_category.find(base.substr(space + 1)); it != m_category.end()) return it->second;
        return {};
    }
private:
    std::unordered_map<std::string, std::string> m_category;
};

inline bool IsGear(std::string_view category) {
    return category.starts_with("weapon") || category.starts_with("armour") || category.starts_with("accessory");
}
// Small items whose modifiers are the whole price, the magic ones too.
inline bool IsModItem(std::string_view category) {
    return category == "jewel" || category == "map.tablet" || category == "sanctum.relic";
}

// "Gain 12% of Damage as Extra Cold Damage": buyers of a jewel add these up, whatever the kind.
inline constexpr const char* kExtraDamage[] = { "Gain #% of Damage as Extra Fire Damage", "Gain #% of Damage as Extra Cold Damage", "Gain #% of Damage as Extra Lightning Damage", "Gain #% of Damage as Extra Chaos Damage" };
inline bool IsExtraDamage(std::string_view t) { return std::find(std::begin(kExtraDamage), std::end(kExtraDamage), t) != std::end(kExtraDamage); }

// ---- What a modifier is worth in a search -----------------------------------------------------------
// 4 is what an item is bought for (a listing without it is another item), 3 sets the price, 2 adds to it, 1 says
// little, 0 is not worth asking for. By the site's text.
inline int StatWeight(std::string_view t) {
    static constexpr std::string_view nothing[] = { "Thorns", "Light Radius", "Stun Threshold", "Ailment", "Requirement", "per enemy killed",
        "Enemies you kill", "Accuracy", "Stun Buildup", "Freeze Buildup", "Flask", "Charm", "Knockback", "Presence", "duration on you",
        "Duration on you", "Life Regeneration per second", "Life per second" };
    static constexpr std::string_view key[] = { "to Level of all", "increased Movement Speed", "to Spirit", "increased Spirit", "Rarity of Items",
        "additional Projectile", "additional Arrow" };
    static constexpr std::string_view best[] = { "Critical", "Attack Speed", "Cast Speed", "Skill Speed", "as Extra", "as extra", "Spell Damage",
        "increased Physical Damage", "Elemental Damage with Attacks", "to maximum Energy Shield", "increased maximum Energy Shield", "increased Energy Shield",
        "also applies to Elemental" };
    static constexpr std::string_view good[] = { "maximum Life", "Resistance", "to Strength", "to Dexterity", "to Intelligence", "Attributes",
        "maximum Mana", "Damage", "damage to Attacks", "Armour", "Evasion", "Leech", "Cooldown", "Deflection", "Runic Ward", "Mana Regeneration" };
    for (const auto n : nothing) if (Has(t, n)) return 0;
    for (const auto k : key) if (Has(t, k)) return 4;
    for (const auto b : best) if (Has(t, b)) return 3;
    for (const auto g : good) if (Has(t, g)) return 2;
    return 1;
}

// Whether a rare is bought for this modifier: 2 = for this alone, 1 = with others, 0 = not, or its roll is a low one.
inline int GoodModifier(std::string_view t, int weight, std::optional<double> v) {
    if (weight >= 4) return 2;
    if (weight < 2) return 0;
    static constexpr std::pair<std::string_view, double> low[] = { { "# to maximum Life", 60 }, { "# to maximum Mana", 70 }, { "Elemental Resistances", 10 }, { "Chaos Resistance", 12 },
        { "Resistance", 25 }, { "to all Attributes", 10 }, { "# to Strength", 22 }, { "# to Dexterity", 22 }, { "# to Intelligence", 22 } };
    for (const auto& [text, least] : low) if (Has(t, text)) return !v || *v >= least ? 1 : 0;
    return 1;
}

// Runes by their name: "Greater Iron Rune", "Farrul's Rune of the Chase". Idols and soul cores are not.
inline bool IsRune(std::string_view base) {
    for (size_t at = base.find("Rune"); at != std::string_view::npos; at = base.find("Rune", at + 4))
        if ((at == 0 || base[at - 1] == ' ') && (at + 4 == base.size() || base[at + 4] == ' ')) return true;
    return false;
}

// The bound a little below a roll: whole numbers stay whole, "+1 to Level" never becomes "at least 0".
inline double Below(double value, double percent) {
    const double size = std::fabs(value), scale = size >= 10 ? 1 : size < 2.3 ? 100 : 10;
    const double moved = value - size * percent / 100.0;
    if (value == std::floor(value) && size < 10) return std::floor(moved + 0.5 + 1e-9);
    return std::floor(moved * scale + 1e-9) / scale;
}

inline bool Reduces(std::string_view t) { return Has(t, " reduced ") || Has(t, " less ") || Has(t, " slower"); }

// Whether a lower number of this modifier is the better one.
inline bool LessIsMore(std::string_view t) {
    static constexpr std::string_view yes[] = { "Charges used", "Charges per use", "Requirement", "Mana Cost of", "Cost of Skills", "Speed Penalty", "uration on you", "Chill on you",
        "Shock on you", "Ignite on you", "Curses on you", "amage taken", "Life Loss" };
    static constexpr std::string_view no[] = { "Recoup", "nemies", "taken as", "Efficiency" };
    const bool less = std::any_of(std::begin(yes), std::end(yes), [&](std::string_view y) { return Has(t, y); }) && std::none_of(std::begin(no), std::end(no), [&](std::string_view n) { return Has(t, n); });
    return less != Reduces(t);   // of "#% reduced Charges used" more is better
}

// How much worse a unique's roll may be: a part of what the modifier can roll. Nearly the same is the same for a small range.
inline double RollBound(double value, double width, double percent, bool less) {
    const double slack = width * percent / 100;
    if (value != std::floor(value)) return std::floor((less ? value + slack : value - slack) * 100 + 0.5) / 100;
    return less ? value + std::round(slack) : value - std::round(slack);
}

// The roll of a unique as the site counts it: "30% reduced" of its "#% increased" is -30, whatever the game counts, and
// "4% increased" of its "#% reduced" is -4.
inline std::optional<double> RollValue(const Stat& s, std::string_view site);

struct Filter { std::string id; double min = 0; bool hasMin = false; int weight = 1; bool atMost = false; };   // atMost: `min` is the most

struct Search {
    std::string body;        // the request; "" when the item is not worth one
    std::vector<std::string> wider;   // for when the one before found nothing, each wider than the last
    bool freeFirst = false;  // `body` asks for free prefixes and suffixes, `wider` never does and starts with the same search without them
    bool weak = false;       // no modifier anyone pays for: not searched
};

struct SearchOptions {
    double percentBelow = 10;       // how far below the item's rolls a listing may be
    bool   skipWeak = true;
    int    goodRare = 2;            // with skipWeak: how many good modifiers a rare needs to be searched
    bool   allMagic = false;        // magic gear with one good modifier too, or none without skipWeak; else only with two
    bool   emptySlots = true;       // free prefixes and suffixes count too
    bool   exactBase = false;       // rare and magic gear only among the same base; everything else always is
    bool   runeSockets = false;     // at least as many rune sockets
    bool   rareLevel = false;       // rare gear and jewels of at least the same item level
    bool   requirement = false;     // rare and magic gear and jewels with at least the same level requirement
    std::string status = "securable";

};

// What a search asks for besides the stats.
struct Extra {
    std::array<int, 3> defences{};   // at least this much armour, evasion, energy shield; 0 = any
    bool sameBase = false, anyLevel = false;   // anyLevel: of any item level, requirement and number of rune sockets
    bool fewerUnrevealed = false;   // one unrevealed modifier is enough
    int emptyPrefixes = 0, emptySuffixes = 0;   // free to craft on, at least
    int dps = 0, physical = 0, elemental = 0;   // a weapon's damage per second at least; 0 = any
    // Damage added to attacks: `lines` of these four stats, each at least `least`, one of them at least `most`.
    std::vector<std::string> added;
    double least = 0, most = 0;
    int lines = 0;
};

// The extra damage of a jewel. The site refuses its "Weighted Sum" without a login (too complex), so the total is asked
// for as: as many of these modifiers, whatever the kinds, each at least the lowest, and one at least the highest.
struct DamageLines {
    double high = 0, low = 0;
    int count = 0;
    void Add(double v) { high = count ? (std::max)(high, v) : v; low = count ? (std::min)(low, v) : v; ++count; }
};
inline json AnyOf(const std::vector<std::string>& ids, std::optional<double> min, std::optional<double> max, int need) {
    json list = json::array();
    for (const std::string& id : ids) {
        json e{ { "id", id } };
        if (min) e["value"]["min"] = *min;
        if (max) e["value"]["max"] = *max;
        list.push_back(std::move(e));
    }
    return json{ { "type", "count" }, { "filters", list }, { "value", { { "min", need } } } };
}
inline std::vector<std::string> ExtraDamageIds(const StatTable& table) {
    std::vector<std::string> out;
    for (const char* text : kExtraDamage) if (std::string id = table.IdOf("explicit", text); !id.empty()) out.push_back(std::move(id));
    return out;
}

inline std::string ComposeQuery(const Item& item, const std::string& category, const std::vector<Filter>& filters, int missing,
                                const SearchOptions& o, const Extra& extra = {}) {
    json q, f = json::object();
    q["status"]["option"] = o.status;
    const bool gear = IsGear(category);
    if (item.rarity == Rarity::Unique) {
        if (!item.name.empty()) q["name"] = item.name;
        if (!category.empty()) q["type"] = item.base;   // else a name in the game's language
        f["type_filters"]["filters"]["rarity"]["option"] = "unique";
    } else if (item.crafting) {
        q["type"] = item.base;
        f["type_filters"]["filters"]["rarity"]["option"] = item.rarity == Rarity::Magic ? "magic" : "normal";
    } else if (!item.identified) {
        q["type"] = item.base;
        f["type_filters"]["filters"]["rarity"]["option"] = item.rarity == Rarity::Magic ? "magic" : "rare";
    } else if (gear) {
        if (extra.sameBase || o.exactBase) q["type"] = item.base;
        f["type_filters"]["filters"]["category"]["option"] = category;
        f["type_filters"]["filters"]["rarity"]["option"] = item.rarity == Rarity::Magic ? "magic" : "nonunique";
        static constexpr const char* names[] = { "ar", "ev", "es" };
        for (size_t i = 0; i < 3; ++i)
            if (extra.defences[i] > 0) f["equipment_filters"]["filters"][names[i]]["min"] = extra.defences[i];
        if (extra.dps > 0) f["equipment_filters"]["filters"]["dps"]["min"] = extra.dps;
        if (extra.physical > 0) f["equipment_filters"]["filters"]["pdps"]["min"] = extra.physical;
        if (extra.elemental > 0) f["equipment_filters"]["filters"]["edps"]["min"] = extra.elemental;
    } else {
        q["type"] = item.base;
        if (item.rarity == Rarity::Magic && IsModItem(category)) f["type_filters"]["filters"]["rarity"]["option"] = "magic";
        else if (item.rarity == Rarity::Rare && IsModItem(category)) f["type_filters"]["filters"]["rarity"]["option"] = "rare";
    }
    const bool worn = gear || category == "jewel";
    const bool byLevel = item.byLevel || (o.rareLevel && worn && item.rarity == Rarity::Rare);
    if (o.requirement && worn && item.identified && (item.rarity == Rarity::Rare || item.rarity == Rarity::Magic) && !item.crafting && !extra.anyLevel && item.requiredLevel > 0)
        f["req_filters"]["filters"]["lvl"]["min"] = item.requiredLevel;
    if (byLevel && !extra.anyLevel && item.itemLevel > 0) f["type_filters"]["filters"]["ilvl"]["min"] = (std::min)(item.itemLevel, 82);
    if (o.runeSockets && gear && !extra.anyLevel && item.sockets > 0) f["equipment_filters"]["filters"]["rune_sockets"]["min"] = item.sockets;
    if (item.rarity != Rarity::Other) {
        if (!item.corrupted) f["misc_filters"]["filters"]["corrupted"]["option"] = "false";
        if (item.mirrored) f["misc_filters"]["filters"]["mirrored"]["option"] = "true";
        if (!item.identified) f["misc_filters"]["filters"]["identified"]["option"] = "false";
    }
    f["trade_filters"]["filters"]["collapse"]["option"] = "true";
    q["filters"] = f;

    // `missing` of the lesser stats may be absent from a listing, never one the item is bought for: without that
    // rule the cheapest boots "like" fast ones are all slow.
    json all = json::array(), some = json::array();
    for (const Filter& s : filters) {
        json e{ { "id", s.id } };
        if (s.hasMin) e["value"][s.atMost ? "max" : "min"] = s.min;
        (missing > 0 && s.weight < 4 ? some : all).push_back(std::move(e));
    }
    const auto open = [&](const char* id, int count) {
        if (count > 0) all.push_back({ { "id", id }, { "value", { { "min", count } } } });
    };
    if (item.rarity == Rarity::Unique) open(kUnrevealed, extra.fewerUnrevealed ? (std::min)(1, item.unrevealed) : item.unrevealed);
    open(kEmptyPrefixes, extra.emptyPrefixes);
    open(kEmptySuffixes, extra.emptySuffixes);
    q["stats"] = json::array({ json{ { "type", "and" }, { "filters", all } } });
    if (const int need = static_cast<int>(some.size()) - missing; need > 0)
        q["stats"].push_back(json{ { "type", "count" }, { "filters", some }, { "value", { { "min", need } } } });
    const auto anyOf = [&](double min, int need) {
        q["stats"].push_back(AnyOf(extra.added, min, {}, need));
    };
    if (extra.lines > 0) anyOf(extra.most, 1);
    if (extra.lines > 1) anyOf(extra.least, extra.lines);
    return json{ { "query", q }, { "sort", { { "price", "asc" } } } }.dump(-1, ' ', false, json::error_handler_t::replace);
}

// The value the trade site compares: the shown number, and the middle of "Adds # to #".
inline std::optional<double> StatValue(const Stat& s) {
    std::vector<double> n;
    Template(s.text, &n);
    if (n.empty()) return std::nullopt;
    if (n.size() == 2 && Has(s.text, " to ") && s.v1 != 0) return (n[0] + n[1]) / 2;
    if (n.size() != 1) return std::nullopt;
    // "10% reduced X" is -10 of the site's "#% increased X".
    return s.v0 < 0 && n[0] > 0 ? -n[0] : n[0];
}

// The same for one stat of the site: of "20% increased Damage for 4 seconds" the 20, as the site's text has a "#" for it.
inline std::optional<double> StatValue(const Stat& s, std::string_view site) {
    if (site.find('#') == std::string_view::npos) return std::nullopt;   // it is there or not
    std::vector<double> n, all;
    const std::string mine = Template(s.text, &n), plain = Replace(StripMarkup(site), " (Local)", "");
    std::string theirs;
    std::vector<bool> wanted;   // of each number of the text: whether the site asks for it
    for (size_t i = 0; i < plain.size();) {
        if (plain[i] == '#') { wanted.push_back(true); theirs += '#'; ++i; continue; }
        if (!std::isdigit(static_cast<unsigned char>(plain[i]))) { if (plain[i] != '+' || i + 1 >= plain.size() || plain[i + 1] != '#') theirs += plain[i]; ++i; continue; }
        wanted.push_back(false);
        theirs += '#';
        while (i < plain.size() && (std::isdigit(static_cast<unsigned char>(plain[i])) || (plain[i] == '.' && i + 1 < plain.size() && std::isdigit(static_cast<unsigned char>(plain[i + 1]))))) ++i;
    }
    if (n.empty()) return s.v0 > 0 && s.v0 <= 100 && !s.text.empty() && s.text.find('#') == std::string::npos ? std::optional<double>(s.v0) : std::nullopt;   // "Inflict Exposure on Hit" is a chance of 100%
    if (n.size() == 1 && Has(site, "-#")) return std::fabs(n[0]);   // the site has the minus in its text
    if (n.size() < 2 || wanted.size() != n.size() || Replace(mine, "reduced", "increased") != Replace(theirs, "reduced", "increased")) return StatValue(s);
    for (size_t i = 0; i < n.size(); ++i) if (wanted[i]) all.push_back(n[i]);
    if (all.size() == 2 || all.size() == 4) return std::accumulate(all.begin(), all.end(), 0.0) / static_cast<double>(all.size());
    return Reduces(s.text) && !Reduces(site) ? -std::fabs(all[0]) : all[0];
}

inline std::optional<double> RollValue(const Stat& s, std::string_view site) {
    auto v = StatValue(s, site);
    const bool down = Reduces(s.text);
    if (v && (down || Has(s.text, " increased ") || Has(s.text, " more ") || Has(s.text, " faster"))) v = down == Reduces(site) ? std::fabs(*v) : -std::fabs(*v);
    return v;
}

// A jewel that grants a passive, a keystone, an affinity: bought for which one it is, whatever its numbers.
inline bool NamesOnly(const Item& item, const std::string& category, const StatTable& table) {
    return item.rarity == Rarity::Unique && category == "jewel" && std::any_of(item.stats.begin(), item.stats.end(), [&](const Stat& s) {
        const auto e = IsRoll(s) ? table.Find(s, item.base) : std::nullopt;
        return e && e->choice;
    });
}

inline Search BuildSearch(const Item& item, const std::string& category, const StatTable& table, const SearchOptions& o,
                          const Weapon* base = nullptr) {
    Search out;
    const bool gear = IsGear(category), mods = IsModItem(category);
    if (!item.identified) {   // nothing is known but what it is; when nobody sells one of this level: of any level
        out.body = ComposeQuery(item, category, {}, 0, o);
        Extra any;
        any.anyLevel = true;
        if (std::string wide = ComposeQuery(item, category, {}, 0, o, any); wide != out.body) out.wider.push_back(std::move(wide));
        return out;
    }
    const bool drawn = item.rarity == Rarity::Unique && HasRolls(item);
    if (item.rarity == Rarity::Unique && !drawn && item.unrevealed > 0) {
        out.body = ComposeQuery(item, category, {}, 0, o);
        Extra any;
        any.anyLevel = any.fewerUnrevealed = true;
        if (std::string wide = ComposeQuery(item, category, {}, 0, o, any); wide != out.body) out.wider.push_back(std::move(wide));
        return out;
    }
    if ((item.rarity == Rarity::Unique && !drawn) || item.crafting || (!gear && !mods && !drawn)) {
        out.body = ComposeQuery(item, category, {}, 0, o);
        if (o.runeSockets && gear && item.sockets > 0) {   // when nobody sells one with as many: any number, the rest as asked
            SearchOptions any = o;
            any.runeSockets = false;
            out.wider.push_back(ComposeQuery(item, category, {}, 0, any));
        }
        return out;
    }

    static const std::map<std::string, int> resist = { { "#% to Fire Resistance", 1 }, { "#% to Cold Resistance", 1 },
        { "#% to Lightning Resistance", 1 }, { "#% to all Elemental Resistances", 3 } };
    struct Line { Filter f; double value = 0, width = -1; };
    std::vector<Line> lines;
    double elemental = 0, life = 0;
    int elementalLines = 0;
    const bool named = drawn && NamesOnly(item, category, table);
    DamageLines extraDamage;   // of a jewel
    bool hasLife = false;
    int score = 0, good = 0, goodLines = 0;
    // Armour pieces are bought for what they add up to: 80% more of a weak base is still little.
    std::array<double, 3> flat{}, increased{};
    const bool body = category.starts_with("armour") && (item.defences[0] > 0 || item.defences[1] > 0 || item.defences[2] > 0);
    const bool weapon = category.starts_with("weapon");
    bool physical = false;
    // A weapon is bought for its damage per second: fire, cold and lightning add up, whatever the mix.
    double addedPhysical = 0, morePhysical = 0, addedElemental = 0, faster = 0;
    bool damage = false;
    std::vector<double> toAttacks;   // damage added to attacks by a ring, gloves, a quiver
    for (const Stat& s : item.stats) {
        if (drawn && !IsRoll(s)) continue;
        const auto e = table.Find(s, item.base);
        if (!e) continue;
        if (s.implicit && !drawn) {   // comes with the base: buyers look at the rolls, but the site's totals count it
            if (const auto v = StatValue(s, e->text); v && gear) {
                if (const auto r = resist.find(e->text); r != resist.end()) elemental += r->second * *v;
                else if (e->text == "# to maximum Life") life += *v;
            }
            continue;
        }
        const std::optional<double> v = e->choice ? std::nullopt : StatValue(s, e->text);
        int w = StatWeight(e->text);
        if (mods && !drawn) w = (std::max)(w, 2);
        if (category == "jewel" && v && *v > 0 && IsExtraDamage(e->text)) { extraDamage.Add(*v); continue; }
        if (drawn) {   // compared with the others of its name, line by line; of a large pool only what buyers look for
            const auto roll = e->choice ? std::nullopt : RollValue(s, e->text);
            if (e->choice) {   // which notable, which affinity: what this copy is bought for
                if (std::none_of(lines.begin(), lines.end(), [&](const Line& l) { return l.f.id == e->id; })) lines.push_back({ { e->id, 0, false, 3 } });
                continue;
            }
            if (named) continue;
            if (!roll) {   // it has the line or not
                if (s.drawn && std::none_of(lines.begin(), lines.end(), [&](const Line& l) { return l.f.id == e->id; })) lines.push_back({ { e->id, 0, false, 3 } });
                continue;
            }
            if (!RolledUnique(item.name)) w = (std::max)(w, 2);
            if (Has(e->text, "Charm Slot")) w = 4;   // never one with fewer
            if (w == 0) continue;
            const auto same = std::find_if(lines.begin(), lines.end(), [&](const Line& l) { return l.f.id == e->id; });
            if (same != lines.end()) { same->value += *roll; same->width += (std::max)(0.0f, s.width); }   // two of the same are one to the site
            else lines.push_back({ { e->id, 0, true, w, LessIsMore(e->text) }, *roll, s.width });
            continue;
        }
        if (v && *v < 0) w = 0;      // a drawback is nothing to ask for
        if (w >= 2) score += w;
        if (const int g = GoodModifier(e->text, w, v)) { good += g; ++goodLines; }
        if (s.key.starts_with("local_")) {
            if (weapon && base && v) {
                const bool adds = e->text.starts_with("Adds # to # ");
                if (e->text.starts_with("#% increased Physical Damage")) { morePhysical += *v; damage = true; continue; }
                if (e->text.starts_with("#% increased Attack Speed")) { faster += *v; continue; }
                if (adds && Has(e->text, "Physical")) { addedPhysical += *v; damage = true; continue; }
                if (adds && (Has(e->text, "Fire") || Has(e->text, "Cold") || Has(e->text, "Lightning"))) { addedElemental += *v; damage = true; continue; }
            }
            if (weapon && Has(e->text, "Physical Damage")) physical = true;
            if (body && v) {
                static constexpr std::string_view kinds[] = { "Armour", "Evasion", "Energy Shield" };
                const bool percent = e->text.starts_with("#% increased "), plain = e->text.starts_with("# to ");
                bool any = false;
                for (size_t i = 0; i < 3 && (percent || plain); ++i)
                    if (Has(e->text, kinds[i])) { (percent ? increased : flat)[i] += *v; any = true; }
                if (any) continue;
            }
        }
        if (gear && !weapon && v && e->text.starts_with("Adds # to # ") && e->text.ends_with(" to Attacks")) { toAttacks.push_back(*v); continue; }
        if (gear && v) {
            if (const auto r = resist.find(e->text); r != resist.end()) { elemental += r->second * *v; ++elementalLines; continue; }
            if (e->text == "# to maximum Life") { life += *v; hasLife = true; continue; }
        }
        if (w == 0) continue;
        Line l;
        l.f = { e->id, 0, v.has_value(), w };
        l.value = v.value_or(0);
        lines.push_back(std::move(l));
    }
    // Buyers ask for sums, not for the one line that gives it.
    if (elementalLines) lines.push_back({ { "pseudo.pseudo_total_elemental_resistance", 0, true, 2 }, elemental });
    if (hasLife) lines.push_back({ { "pseudo.pseudo_total_life", 0, true, 2 }, life });

    if (drawn && lines.empty() && !extraDamage.count) {   // nothing the site can be asked for: its name
        if (item.listed && !item.unrevealed) out.weak = true;
        else out.body = ComposeQuery(item, category, {}, 0, o);
        return out;
    }
    const bool bulk = body || damage || faster > 0 || !toAttacks.empty() || extraDamage.count > 0;   // asked for by its totals
    if (gear && item.rarity == Rarity::Magic && !item.all && !o.allMagic && goodLines < 2) { out.weak = true; return out; }
    if (gear && !drawn && o.skipWeak && !item.all && (item.rarity == Rarity::Rare ? good < o.goodRare : score < 2)) { out.weak = true; return out; }
    // A magic item with no modifier to ask for is worth its base.
    if (((gear && item.rarity == Rarity::Magic) || (item.all && !drawn)) && lines.empty() && !bulk) {
        Extra same;
        same.sameBase = true;
        out.body = ComposeQuery(item, category, {}, 0, o, same);
        same.anyLevel = true;
        out.wider.push_back(ComposeQuery(item, category, {}, 0, o, same));
        return out;
    }
    if (lines.empty() && !bulk) { out.weak = true; return out; }
    // The lines that say little only when nothing better is there.
    if (extraDamage.count > 0 || std::any_of(lines.begin(), lines.end(), [](const Line& l) { return l.f.weight >= 2; }))
        std::erase_if(lines, [](const Line& l) { return l.f.weight < 2; });
    std::stable_sort(lines.begin(), lines.end(), [](const Line& a, const Line& b) { return a.f.weight > b.f.weight; });
    // A free prefix or suffix can be crafted on, which buyers pay for; a corrupted or mirrored item can not be changed.
    const std::optional<FreeSlots> room = o.emptySlots && !item.corrupted && !item.mirrored ? OpenSlots(item, category) : std::nullopt;
    const bool counted = room && room->prefixes + room->suffixes > 0;
    // Without a login the site refuses a search with too many stats; these sizes it takes.
    const size_t open = !counted ? 0 : (room->prefixes > 0 ? 1 : 0) + (room->suffixes > 0 ? 1 : 0);
    const size_t most = extraDamage.count > 1 ? 2 : extraDamage.count ? 4 - open : toAttacks.empty() ? 6 - open : toAttacks.size() > 1 ? 3 : 4;
    if (lines.size() > most) lines.resize(most);

    std::array<double, 3> total{};
    if (body)
        for (size_t i = 0; i < 3; ++i)
            // The site counts every piece with 20% quality.
            if (item.defences[i] > 0) total[i] = (item.defences[i] + flat[i]) * (1 + increased[i] / 100) * 1.2;
    const auto compose = [&](double percent, int missing, bool sameBase, bool open, bool free = false) {   // `free`: with its free prefixes and suffixes
        Extra extra;
        extra.anyLevel = !open;
        if (counted && free) {
            extra.emptyPrefixes = room->prefixes;
            extra.emptySuffixes = room->suffixes;
        }
        extra.sameBase = sameBase;
        const double part = (100 - percent) / 100;
        if (weapon && base) {
            const double speed = 1000 / base->attackMs * (1 + faster / 100);
            // The site counts the physical damage with 20% quality, the elemental as it is.
            const double pdps = ((base->low + base->high) / 2 + addedPhysical) * (1 + morePhysical / 100) * 1.2 * speed, edps = addedElemental * speed;
            if (damage) {
                extra.dps = static_cast<int>((pdps + edps) * part);
                // What it is mostly made of too: modifiers of attacks and skills use one kind.
                (edps > pdps ? extra.elemental : extra.physical) = static_cast<int>((std::max)(edps, pdps) * part);
            }
        }
        if (!toAttacks.empty()) {
            for (const char* kind : { "Physical Damage", "Fire damage", "Cold damage", "Lightning damage" })
                if (const std::string id = table.IdOf("explicit", std::string("Adds # to # ") + kind + " to Attacks"); !id.empty()) extra.added.push_back(id);
            extra.lines = extra.added.empty() ? 0 : missing > 0 || (counted && lines.size() + 1 > 3) ? 1 : static_cast<int>(toAttacks.size());
            extra.most = Below(*std::max_element(toAttacks.begin(), toAttacks.end()), percent);
            extra.least = Below(*std::min_element(toAttacks.begin(), toAttacks.end()), percent);
        }
        for (size_t i = 0; i < 3; ++i) extra.defences[i] = static_cast<int>(total[i] * (100 - percent) / 100);
        if (extraDamage.count > 0) {
            extra.added = ExtraDamageIds(table);
            extra.lines = extra.added.empty() ? 0 : extraDamage.count;
            extra.most = std::round(extraDamage.high * part);
            extra.least = std::round(extraDamage.low * part);
        }
        std::vector<Filter> filters;
        for (const Line& l : lines) {
            Filter f = l.f;
            if (f.hasMin) f.min = l.width >= 0 ? RollBound(l.value, l.width, percent, f.atMost) : f.atMost ? l.value : Below(l.value, percent);
            filters.push_back(std::move(f));
        }
        return ComposeQuery(item, category, filters, missing, o, extra);
    };
    const int lesser = static_cast<int>(std::count_if(lines.begin(), lines.end(), [](const Line& l) { return l.f.weight < 4; }));
    if (drawn && !extraDamage.count) {
        const int count = static_cast<int>(lines.size());
        out.body = compose(o.percentBelow, 0, false, true);
        if (std::all_of(lines.begin(), lines.end(), [](const Line& l) { return !l.f.hasMin; })) {   // nothing to lower: fewer of them
            for (int without = 1; without < (std::min)(count, 3); ++without) out.wider.push_back(compose(o.percentBelow, without, false, false));
            return out;
        }
        out.wider = { compose((std::max)(25.0, o.percentBelow + 10), count > 2 ? 1 : 0, false, false), compose((std::max)(50.0, o.percentBelow + 20), count / 2, false, false) };
        return out;
    }
    out.body = compose(o.percentBelow, 0, physical, true, true);   // the damage of a weapon's base is not known: the same base first
    out.wider.push_back(compose((std::max)(20.0, o.percentBelow + 10), lesser > 1 ? 1 : 0, physical, lesser > 2 || physical));   // the last search asks for no free slots, any item level, requirement and number of sockets
    if (lesser > 2) out.wider.push_back(compose((std::max)(30.0, o.percentBelow + 20), lesser / 2, false, false));
    else if (physical) out.wider.push_back(compose((std::max)(20.0, o.percentBelow + 10), lesser > 1 ? 1 : 0, false, false));
    if (extraDamage.count > 0 && lesser > 0) out.wider.push_back(compose((std::max)(20.0, o.percentBelow + 10), lesser, false, false));   // the damage alone
    // Nobody sells one like it: by itself only the widest search is worth a second try. The player's own go step by step.
    if (gear && item.rarity == Rarity::Rare && !item.all && out.wider.size() > 1) out.wider = { out.wider.back() };
    // Nobody sells one with such free prefixes and suffixes: first the same without them.
    if (counted) { out.wider.insert(out.wider.begin(), compose(o.percentBelow, 0, physical, true)); out.freeFirst = true; }
    return out;
}

// How worthwhile an item looks, to search the promising ones first.
inline int Promise(const Item& item, const StatTable& table) {
    if (item.rarity == Rarity::Unique) return 12;
    int score = 0;
    for (const Stat& s : item.stats)
        if (const auto e = s.implicit ? std::nullopt : table.Find(s)) { const int w = StatWeight(e->text); score += w * w; }
    return score;
}

// ---- The price from the listings --------------------------------------------------------------------
struct Listing { double amount = 0; std::string currency, account; };

struct Estimate {
    float chaos = 0, low = 0, high = 0;
    int   sellers = 0;      // counted
    bool  sure = false;     // enough sellers who agree
};

inline std::optional<Estimate> EstimatePrice(const std::vector<Listing>& listings, const std::map<std::string, double>& chaosOf) {
    std::map<std::string, double> cheapest;   // a seller counts once
    int unnamed = 0;
    for (const Listing& l : listings) {
        const auto rate = chaosOf.find(l.currency);
        if (rate == chaosOf.end() || !(rate->second > 0) || !(l.amount > 0)) continue;
        const double value = l.amount * rate->second;
        const std::string who = l.account.empty() ? "?" + std::to_string(unnamed++) : l.account;
        const auto [it, added] = cheapest.emplace(who, value);
        if (!added) it->second = (std::min)(it->second, value);
    }
    std::vector<double> p;
    for (const auto& c : cheapest) p.push_back(c.second);
    if (p.empty()) return std::nullopt;
    std::sort(p.begin(), p.end());
    // Bait: far below what the others ask.
    if (p.size() >= 4) {
        const double middle = p[p.size() / 2];
        size_t bait = 0;
        while (bait < p.size() / 3 && p[bait] < middle * 0.4) ++bait;
        p.erase(p.begin(), p.begin() + static_cast<std::ptrdiff_t>(bait));
    }
    const auto at = [&](double q) {
        const double pos = q * static_cast<double>(p.size() - 1);
        const size_t i = static_cast<size_t>(pos);
        return i + 1 < p.size() ? p[i] + (p[i + 1] - p[i]) * (pos - static_cast<double>(i)) : p.back();
    };
    Estimate e;
    e.sellers = static_cast<int>(p.size());
    e.low = static_cast<float>(p.front());
    e.high = static_cast<float>(at(0.6));
    e.chaos = static_cast<float>(at(0.25));
    e.sure = p.size() >= 5 && e.high <= e.low * 3;
    return e;
}

// ---- Request limits ---------------------------------------------------------------------------------
// Keeps to the limits the site states in its answers ("5:10:60" = 5 requests in 10 s, else blocked for 60 s).
// Times are unix seconds, so the history survives a restart.
class Limiter {
public:
    struct Rule { int max, window; };
    explicit Limiter(std::vector<Rule> rules, int share = 80) : m_rules(std::move(rules)), m_share(share) {}

    void SetShare(int percent) { m_share = std::clamp(percent, 10, 100); }

    // The rule over hours (600 searches in 6 hours): how much of it is used, and whether the share is.
    struct Hours { int used = 0, max = 0, hours = 0; bool slow = false; };
    Hours OfHours(int64_t now) const {
        Hours h;
        for (const Rule& r : m_rules)
            if (r.window >= kHours && r.window > h.hours * 3600) {
                h.used = static_cast<int>(std::count_if(m_sent.begin(), m_sent.end(), [&](int64_t at) { return at + r.window >= now; }));
                h.max = r.max;
                h.hours = r.window / 3600;
                h.slow = h.used >= static_cast<int>(Allowed(r));
            }
        return h;
    }

    int64_t WaitSeconds(int64_t now) const {
        int64_t ready = (std::max)(now, m_blockedUntil);
        for (const Rule& r : m_rules) {
            const size_t allowed = Allowed(r);
            size_t first = 0;
            while (first < m_sent.size() && m_sent[first] + r.window < now) ++first;   // a second of reserve
            const size_t used = m_sent.size() - first;
            // Over hours, the share used up does not mean hours without a search: some at a slow pace, and each answer
            // says how many the site really counts. The last few are left to the player's own searches.
            if (used >= allowed && r.window >= kHours && m_share < 100 && used + (std::max)(5, r.max / 100) < static_cast<size_t>(r.max)) {
                const int64_t free = m_sent[first + used - allowed] + r.window + 1;
                ready = (std::max)(ready, (std::min)(free, m_sent.back() + (used * 20 < static_cast<size_t>(r.max) * 19 ? 120 : 600)));
            } else if (used >= allowed) ready = (std::max)(ready, m_sent[first + used - allowed] + r.window + 1);
        }
        return ready - now;
    }
    void Sent(int64_t now) {
        m_sent.push_back(now);
        Trim(now);
    }
    // The X-Rate-Limit-<rule> and -State values of an answer. What others on this connection used counts too.
    void Update(const std::string& limits, const std::string& state, int64_t now) {
        const auto l = Parse(limits), s = Parse(state);
        if (!l.empty()) {
            m_rules.clear();
            for (const auto& t : l) if (t[0] > 0 && t[1] > 0) m_rules.push_back({ t[0], t[1] });
        }
        auto states = s;
        std::sort(states.begin(), states.end(), [](const auto& a, const auto& b) { return a[1] < b[1]; });
        int inner = -1;   // the next smaller window
        for (const auto& t : states) {
            if (t[2] > 0) Block(now, t[2]);
            size_t mine = 0;
            for (const int64_t at : m_sent) if (at + t[1] >= now) ++mine;
            // What the smaller window did not show happened before it: never counted as just now.
            for (; mine < static_cast<size_t>((std::max)(0, (std::min)(t[0], 2000))); ++mine) m_sent.push_back(now - inner - 1);
            inner = t[1];
        }
        std::sort(m_sent.begin(), m_sent.end());
        // The site counts fewer over its longest window: what was dated too late above has run out.
        if (!states.empty() && states.back()[1] >= kHours) {
            const int window = states.back()[1];
            int counted = 0;
            for (const auto& t : states) if (t[1] == window) counted = (std::max)(counted, t[0]);
            const auto from = std::find_if(m_sent.begin(), m_sent.end(), [&](int64_t at) { return at + window >= now; });
            const auto mine = m_sent.end() - from;
            if (counted > 0 && mine > counted) m_sent.erase(from, from + (mine - counted));
        }
        Trim(now);
    }
    void Block(int64_t now, int64_t seconds) { m_blockedUntil = (std::max)(m_blockedUntil, now + (std::max<int64_t>)(seconds, 1)); }

    json Save() const { return { { "sent", m_sent }, { "blocked", m_blockedUntil } }; }
    void Load(const json& j, int64_t now) {
        if (!j.is_object()) return;
        m_sent.clear();
        if (j.contains("sent") && j["sent"].is_array())
            for (const json& t : j["sent"])
                if (t.is_number_integer() && t.get<int64_t>() <= now) m_sent.push_back(t.get<int64_t>());
        std::sort(m_sent.begin(), m_sent.end());
        if (j.contains("blocked") && j["blocked"].is_number_integer())
            m_blockedUntil = (std::min)(j["blocked"].get<int64_t>(), now + 7200);   // a changed clock must not block for ever
        Trim(now);
    }

private:
    static constexpr int kHours = 3600;
    size_t Allowed(const Rule& r) const { return static_cast<size_t>((std::max)(1, (std::min)(r.max - 1, r.max * m_share / 100))); }
    void Trim(int64_t now) {
        int longest = 0;
        for (const Rule& r : m_rules) longest = (std::max)(longest, r.window);
        while (!m_sent.empty() && m_sent.front() + longest + 1 < now) m_sent.pop_front();
    }
    static std::vector<std::array<int, 3>> Parse(const std::string& text) {
        std::vector<std::array<int, 3>> out;
        std::stringstream in(text);
        for (std::string part; std::getline(in, part, ',');) {
            std::array<int, 3> t{};
            if (std::sscanf(part.c_str(), "%d:%d:%d", &t[0], &t[1], &t[2]) == 3) out.push_back(t);
        }
        return out;
    }
    std::vector<Rule> m_rules;
    int m_share;
    std::deque<int64_t> m_sent;   // ascending
    int64_t m_blockedUntil = 0;
};

// ---- The price cache --------------------------------------------------------------------------------
enum class State : int { None = 0, Waiting = 1, Priced = 2, NoListings = 3, Weak = 4 };

struct Price {
    State   state = State::None;
    float   chaos = 0, low = 0, high = 0;
    int     sellers = 0;
    bool    sure = false;
    bool    atLeast = false;  // from a wider search: the item is better than what it was compared with
    int64_t time = 0;         // when it was searched, unix seconds
    std::string label;        // for the list in the settings
    bool    noFree = false;   // nobody sells one with as many free prefixes and suffixes: searched without them
};

class Cache {
public:
    static constexpr size_t kMost = 20000;

    const Price* Find(uint64_t key) const {
        const auto it = m_prices.find(key);
        return it == m_prices.end() ? nullptr : &it->second;
    }
    void Put(uint64_t key, Price p) { m_prices[key] = std::move(p); }
    void Clear() { m_prices.clear(); }
    size_t Size() const { return m_prices.size(); }

    // Old enough to be searched again, once the item is seen. 0 hours: never by itself, only when the player asks.
    static bool Stale(const Price& p, int64_t now, int64_t hours) {
        if (hours <= 0) return false;
        return now - p.time >= hours * 3600 || p.time > now + 3600;
    }

    void Prune(int64_t now, int64_t days = 14) {
        std::erase_if(m_prices, [&](const auto& e) { return now - e.second.time > days * 86400; });
        if (m_prices.size() <= kMost) return;
        std::vector<int64_t> times;
        for (const auto& e : m_prices) times.push_back(e.second.time);
        std::nth_element(times.begin(), times.end() - kMost, times.end());
        const int64_t cut = *(times.end() - kMost);
        std::erase_if(m_prices, [&](const auto& e) { return e.second.time < cut; });
    }

    std::string Save(const std::string& league) const {
        json items = json::array();
        for (const auto& [key, p] : m_prices)
            if (p.state == State::Priced || p.state == State::NoListings)
            {
                items.push_back({ std::to_string(key), static_cast<int>(p.state), p.chaos, p.low, p.high, p.sellers, p.sure, p.atLeast, p.time, p.label });
                if (p.noFree) { items.back().push_back(nullptr); items.back().push_back(true); }
            }
        return json{ { "version", 1 }, { "league", league }, { "items", items } }.dump(-1, ' ', false, json::error_handler_t::replace);
    }
    // False for a damaged file or another league's: the cache is empty then.
    bool Load(const std::string& text, const std::string& league) {
        m_prices.clear();
        const json j = json::parse(text, nullptr, false);
        if (!j.is_object() || j.value("version", json(0)) != json(1) || j.value("league", json("")) != json(league) || !j.contains("items") ||
            !j["items"].is_array())
            return false;
        for (const json& e : j["items"]) {
            if (!e.is_array() || (e.size() != 10 && e.size() != 11 /* before 0.6.0 */ && e.size() != 12) || !e[0].is_string() || !e[1].is_number_integer() || !e[2].is_number() || !e[3].is_number() ||
                !e[4].is_number() || !e[5].is_number_integer() || !e[6].is_boolean() || !e[7].is_boolean() || !e[8].is_number_integer() || !e[9].is_string())
                continue;
            const int state = e[1];
            if (state != static_cast<int>(State::Priced) && state != static_cast<int>(State::NoListings)) continue;
            const uint64_t key = std::strtoull(e[0].get_ref<const std::string&>().c_str(), nullptr, 10);
            if (key) m_prices[key] = { static_cast<State>(state), e[2], e[3], e[4], e[5], e[6], e[7], e[8], e[9], e.size() == 12 };
        }
        return true;
    }

private:
    std::unordered_map<uint64_t, Price> m_prices;
};

}  // namespace Market
