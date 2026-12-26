#pragma once
// What the player's stash tabs hold, as last seen: the worth of the whole stash. A tab is known again by its
// content: the game numbers its tabs as they are opened.
#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <unordered_map>
#include <vector>
#include <nlohmann/json.hpp>

namespace Market {

struct Kept {
    uint64_t place = 0;   // its cell and name
    uint64_t rolls = 0;   // its modifiers; 0 = none or not read
    uint64_t key = 0;     // the market's price; 0 = priced by the program
    uint64_t at = 0;      // where the item lies in memory: an item of this moment, never saved
    int      stack = 1;
    float    chaos = 0;   // of one, as last known; 0 = no price yet
    bool Same(const Kept& o) const { return place == o.place && (rolls == o.rolls || !rolls || !o.rolls); }
};

class Tabs {
public:
    // A tab as it is now, with the game's number for it (0 = not known). The same items in the same cells: the same tab,
    // and while the stash stays open, one item that is still there is enough. The game numbers its
    // tabs as they are opened, anew after a login: a number holds only while the stash stays open.
    void See(std::vector<Kept> items, int id = 0) {
        std::sort(items.begin(), items.end(), [](const Kept& a, const Kept& b) { return a.place < b.place; });
        const auto its = [&](size_t i) { return id && m_tabs[i].id == id; };
        if (items.empty()) {   // emptied before the player's eyes; else it may just not be loaded
            for (size_t i = 0; i < m_tabs.size(); ++i) if (its(i) && m_tabs[i].open && ++m_tabs[i].empty >= 3) { m_tabs.erase(m_tabs.begin() + i); m_dirty = true; break; }
            return;
        }
        size_t tab = kNone, best = 0;
        for (size_t i = 0; i < m_tabs.size(); ++i) {
            const Tab& t = m_tabs[i];
            if (t.open ? its(i) && Common(t.items, items, false) > 0 : Common(t.items, items, true) > 0) { tab = i; break; }
            if (id && t.open && t.id != id) continue;   // certainly another
            const size_t n = Common(t.items, items, false);
            if (n > best && n * 2 >= (std::max)(t.items.size(), items.size())) { best = n; tab = i; }
        }
        if (tab == kNone) for (size_t i = 0; i < m_tabs.size(); ++i) if (its(i) && m_tabs[i].open) tab = i;   // all of it is new
        if (tab == kNone) { tab = m_tabs.size(); m_tabs.emplace_back(); }
        if (id) for (Tab& t : m_tabs) if (t.id == id) t.id = 0, t.open = false;
        Tab& t = m_tabs[tab];
        if (id) t.id = id, t.open = true;
        t.empty = 0;
        // A price known before stays until there is another.
        std::unordered_map<uint64_t, float> before;
        for (const Kept& k : t.items) if (k.key && k.chaos > 0) before[k.key] = k.chaos;
        for (Kept& k : items) if (k.key && k.chaos <= 0) if (const auto it = before.find(k.key); it != before.end()) k.chaos = it->second;
        const bool same = t.items.size() == items.size() && std::equal(items.begin(), items.end(), t.items.begin(), [](const Kept& a, const Kept& b) { return a.place == b.place && a.rolls == b.rolls && a.key == b.key && a.stack == b.stack && a.chaos == b.chaos; });
        t.items = std::move(items);
        m_dirty |= !same;
    }
    void Close() { for (Tab& t : m_tabs) t.open = false, t.id = 0; }
    void Clear() { m_tabs.clear(); m_dirty = true; }
    size_t Count() const { return m_tabs.size(); }

    // price(key): what the market says now of one, 0 = nothing.
    template <class F> float Worth(F&& price) {
        double sum = 0;
        for (Tab& tab : m_tabs) for (Kept& k : tab.items) {
            if (k.key) if (const float now = price(k.key); now > 0 && now != k.chaos) { k.chaos = now; m_dirty = true; }
            sum += static_cast<double>(k.chaos) * k.stack;
        }
        return static_cast<float>(sum);
    }

    void Load(const std::filesystem::path& file) {
        std::ifstream f(file, std::ios::binary);
        if (!f) return;
        const auto j = nlohmann::json::parse(f, nullptr, false);
        if (!j.is_array()) return;
        try {
            std::vector<Tab> tabs;
            for (const auto& t : j) {
                auto& tab = tabs.emplace_back().items;
                for (const auto& k : t) tab.push_back({ k.at(0).get<uint64_t>(), k.at(1).get<uint64_t>(), k.at(2).get<uint64_t>(), 0, k.at(3).get<int>(), k.at(4).get<float>() });
                if (tab.empty()) tabs.pop_back();
            }
            m_tabs = std::move(tabs);
            m_dirty = false;
        } catch (const nlohmann::json::exception&) {}
    }
    void Save(const std::filesystem::path& file) {
        if (!m_dirty) return;
        auto j = nlohmann::json::array();
        for (const Tab& tab : m_tabs) {
            auto t = nlohmann::json::array();
            for (const Kept& k : tab.items) t.push_back({ k.place, k.rolls, k.key, k.stack, k.chaos });
            j.push_back(std::move(t));
        }
        std::error_code ec;
        std::filesystem::create_directories(file.parent_path(), ec);
        std::filesystem::path fresh = file;
        fresh += ".new";
        { std::ofstream f(fresh, std::ios::binary); f << j.dump(); if (!f) return; }
        std::filesystem::rename(fresh, file, ec);
        if (!ec) m_dirty = false;
    }

private:
    struct Tab { std::vector<Kept> items; int id = 0; bool open = false; int empty = 0; };   // open: seen with this number since the stash was opened
    static constexpr size_t kNone = static_cast<size_t>(-1);
    // How many items both hold; with `very`, the very same ones. Both lists are sorted by place.
    static size_t Common(const std::vector<Kept>& a, const std::vector<Kept>& b, bool very) {
        size_t n = 0;
        for (size_t i = 0, k = 0; i < a.size() && k < b.size();) {
            if (a[i].place < b[k].place) ++i;
            else if (b[k].place < a[i].place) ++k;
            else { if (very ? a[i].at && a[i].at == b[k].at : a[i].Same(b[k])) ++n; ++i; ++k; }
        }
        return n;
    }

    std::vector<Tab> m_tabs;
    bool m_dirty = false;
};

}   // namespace Market
