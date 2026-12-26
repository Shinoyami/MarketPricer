#pragma once
// What the player's stash tabs hold, as last seen: the worth of the whole stash. The game shows one tab at a time and
// names none, so a tab is known again by its content.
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
    // The open tab as it is now. The same items in the same cells: the same tab. While it stays open, one item that is
    // still there is enough, so that it may be filled or emptied.
    void See(std::vector<Kept> items) {
        std::sort(items.begin(), items.end(), [](const Kept& a, const Kept& b) { return a.place < b.place; });
        if (items.empty()) {   // its last item was taken; from a fuller tab it is another, empty one
            if (m_open < m_tabs.size() && m_tabs[m_open].size() == 1) { m_tabs.erase(m_tabs.begin() + m_open); m_dirty = true; }
            m_open = kNone;
            return;
        }
        size_t tab = kNone;
        if (m_open < m_tabs.size() && Common(m_tabs[m_open], items, true) > 0) tab = m_open;
        else {
            size_t best = 0;
            for (size_t i = 0; i < m_tabs.size(); ++i) {
                const size_t n = Common(m_tabs[i], items, false);
                if (n > best && n * 2 >= (std::max)(m_tabs[i].size(), items.size())) { best = n; tab = i; }
            }
        }
        if (tab == kNone) { tab = m_tabs.size(); m_tabs.emplace_back(); }
        m_open = tab;
        // A price known before stays until there is another.
        std::unordered_map<uint64_t, float> before;
        for (const Kept& k : m_tabs[tab]) if (k.key && k.chaos > 0) before[k.key] = k.chaos;
        for (Kept& k : items) if (k.key && k.chaos <= 0) if (const auto it = before.find(k.key); it != before.end()) k.chaos = it->second;
        m_tabs[tab] = std::move(items);
        m_dirty = true;
    }
    void Close() { m_open = kNone; }
    void Clear() { m_tabs.clear(); m_open = kNone; m_dirty = true; }
    size_t Count() const { return m_tabs.size(); }

    // price(key): what the market says now of one, 0 = nothing.
    template <class F> float Worth(F&& price) {
        double sum = 0;
        for (auto& tab : m_tabs) for (Kept& k : tab) {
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
            std::vector<std::vector<Kept>> tabs;
            for (const auto& t : j) {
                auto& tab = tabs.emplace_back();
                for (const auto& k : t) tab.push_back({ k.at(0).get<uint64_t>(), k.at(1).get<uint64_t>(), k.at(2).get<uint64_t>(), 0, k.at(3).get<int>(), k.at(4).get<float>() });
                if (tab.empty()) tabs.pop_back();
            }
            m_tabs = std::move(tabs);
            m_open = kNone;
            m_dirty = false;
        } catch (const nlohmann::json::exception&) {}
    }
    void Save(const std::filesystem::path& file) {
        if (!m_dirty) return;
        auto j = nlohmann::json::array();
        for (const auto& tab : m_tabs) {
            auto t = nlohmann::json::array();
            for (const Kept& k : tab) t.push_back({ k.place, k.rolls, k.key, k.stack, k.chaos });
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

    std::vector<std::vector<Kept>> m_tabs;
    size_t m_open = kNone;
    bool m_dirty = false;
};

}   // namespace Market
