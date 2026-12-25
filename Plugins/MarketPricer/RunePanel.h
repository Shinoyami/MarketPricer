#pragma once
// Finds the game's open "Runeshape Combinations" panel in its UI tree, with the mouse and with the controller
// interface. The two are different trees: with a mouse the panel is a window of its own right below the root, with a
// controller it lies deep inside one shared layer of tens of thousands of elements, and its rows may be built
// differently. So nothing here relies on where the panel is: the title is searched among what is visible, and the
// recipe list from the title outwards. STL only: tests/tests.cpp runs it on made-up trees.
#include <algorithm>
#include <cstdint>
#include <functional>
#include <string>
#include <unordered_set>
#include <vector>

#include "RuneshapeLabel.h"

namespace RunePanel {

using Element = uintptr_t;

struct Ui {
    std::function<std::vector<Element>(Element)> children;
    std::function<Element(Element)> parent;              // 0 at the root
    std::function<std::string(Element)> text;            // "" when it has none
    std::function<bool(Element)> visible;                // its own visible bit
    std::function<bool(Element, float&, float&)> size;   // unscaled
};

struct Texts {
    std::vector<std::string> titles, templates;
};

// A label with a count ("3x Orb of Augmentation"), by a template of the game's language. Plain captions are not.
inline bool Counted(const std::string& text, const Texts& t) {
    int count = 0;
    std::string name;
    if (NinjaRuneshape::ParseByTemplate(text, NinjaRuneshape::kEnglishTemplate, count, name)) return true;
    for (const std::string& one : t.templates)
        if (NinjaRuneshape::ParseByTemplate(text, one, count, name)) return true;
    return false;
}

// The rune symbols of a row, which are the recipe's size: its small pictures (about 50x50 with a mouse); when it has
// none itself, the square ones one level deeper, in any size a controller's larger rows may use. The label-only rows of
// the reward pools have none.
inline int Symbols(const Ui& ui, Element row) {
    int own = 0, deeper = 0;
    float w = 0, h = 0;
    const std::vector<Element> children = ui.children(row);
    for (const Element c : children)
        if (c && ui.size(c, w, h) && w >= 30 && w <= 80 && h >= 30 && h <= 80) ++own;
    if (own || children.size() > 40) return own;
    for (const Element c : children) {
        if (!c) continue;
        const std::vector<Element> inner = ui.children(c);
        if (inner.size() > 40) continue;
        for (const Element e : inner)
            if (e && ui.size(e, w, h) && w >= 20 && w <= 140 && h >= 20 && h <= 140 && w <= h * 1.25f && h <= w * 1.25f) ++deeper;
    }
    return deeper;
}

// A row's reward label: its first child with a text, else the first text one level deeper, a counted one if any.
inline Element Label(const Ui& ui, Element row, const Texts& t) {
    if (!row) return 0;
    const std::vector<Element> children = ui.children(row);
    for (const Element c : children)
        if (c && !ui.text(c).empty()) return c;
    if (children.size() > 40) return 0;
    Element any = 0;
    for (const Element c : children) {
        if (!c) continue;
        const std::vector<Element> inner = ui.children(c);
        if (inner.size() > 40) continue;
        for (const Element e : inner) {
            const std::string text = e ? ui.text(e) : std::string();
            if (text.empty()) continue;
            if (Counted(text, t)) return e;
            if (!any) any = e;
        }
    }
    return any;
}

// The recipe row a counted label belongs to: its parent, or the parent's parent when symbols and label each have a
// holder of their own. 0 when there is none. An element with several counted labels is a list, never a row.
inline Element RowOf(const Ui& ui, Element label, const Texts& t) {
    const Element first = ui.parent(label);
    if (!first) return 0;
    if (Symbols(ui, first)) return first;
    const Element second = ui.parent(first);
    if (!second || !Symbols(ui, second)) return 0;
    int counted = 0;
    for (const Element c : ui.children(second)) {
        if (!c) continue;
        if (Counted(ui.text(c), t)) ++counted;
        const std::vector<Element> inner = ui.children(c);
        for (size_t i = 0; i < inner.size() && i < 40; ++i)
            if (inner[i] && Counted(ui.text(inner[i]), t)) ++counted;
        if (counted > 1) return 0;
    }
    return second;
}

// The list a row stands in. Rows may each have a holder of their own: the list is then one level further out, where
// there are several of them.
inline Element ListOf(const Ui& ui, Element row, const Texts& t) {
    const Element list = row ? ui.parent(row) : 0;
    const Element outer = list && ui.children(list).size() == 1 ? ui.parent(list) : 0;
    if (!outer) return list;
    int rows = 0;
    for (const Element c : ui.children(outer))
        if (c && Label(ui, c, t) && Symbols(ui, c) && ++rows > 1) return outer;
    return list;
}

struct Panel {
    Element list = 0;               // its children are the recipe rows
    Element window = 0;             // holds the title and the list
    std::vector<Element> gates;     // the window and what it lies in, below the root: all visible while it is open
};

// A search that goes on across frames: Step works while `more` allows it.
class Search {
public:
    static constexpr int kTitleNodes = 40000, kListNodes = 40000;
    enum class State { Idle, Title, List, Found, NotFound };

    // `roots`: the trees to look in, one after the other. `untitled`: a list without the known title counts too (a
    // controller's panel may show another one).
    void Start(std::vector<Element> roots, Texts texts, bool untitled) {
        *this = Search{};
        for (const Element r : roots)
            if (r && std::find(m_roots.begin(), m_roots.end(), r) == m_roots.end()) m_roots.push_back(r);
        m_texts = std::move(texts);
        m_untitled = untitled;
        NextRoot();
    }
    void Stop() { *this = Search{}; }
    bool Active() const { return m_state == State::Title || m_state == State::List; }
    State Now() const { return m_state; }
    const Panel& Found() const { return m_panel; }
    Element Title() const { return m_title; }   // also when its list was not found
    int Visited() const { return m_total; }

    void Step(const Ui& ui, const std::function<bool()>& more) {
        while (Active() && more()) m_state == State::Title ? TitleStep(ui) : ListStep(ui);
    }

private:
    void NextRoot() {
        if (m_root >= m_roots.size()) { m_state = State::NotFound; return; }
        m_state = State::Title;
        Reset(m_roots[m_root++]);
    }
    void Reset(Element start) {
        m_queue.assign(1, start);
        m_seen.clear();
        m_head = 0;
        m_visited = 0;
    }
    Element Next() {
        while (m_head < m_queue.size()) {
            const Element e = m_queue[m_head++];
            if (e && m_seen.insert(e).second) { ++m_visited; ++m_total; return e; }
        }
        return 0;
    }
    void Push(const Ui& ui, Element e) {
        for (const Element c : ui.children(e))
            if (c && !m_seen.contains(c)) m_queue.push_back(c);
    }
    // What `e` lies in, from its parent on, without the root.
    std::vector<Element> Above(const Ui& ui, Element e) const {
        std::vector<Element> out;
        for (Element p = ui.parent(e); p && p != m_roots[m_root - 1] && out.size() < 32; p = ui.parent(p)) out.push_back(p);
        return out;
    }

    void TitleStep(const Ui& ui) {
        const Element e = m_visited < kTitleNodes ? Next() : 0;
        if (!e) {   // no title in this tree
            if (m_spare) {
                m_panel.list = m_spare;
                m_panel.gates = Above(ui, m_spare);
                m_panel.window = m_panel.gates.empty() ? m_spare : m_panel.gates.front();
                m_state = State::Found;
            } else NextRoot();
            return;
        }
        const bool root = e == m_roots[m_root - 1];
        if (!root && !ui.visible(e)) return;   // the panel's elements stay when it closes
        const std::string text = ui.text(e);
        if (!text.empty() && NinjaRuneshape::TitleMatches(text, m_texts.titles)) {
            m_title = e;
            m_above = Above(ui, e);
            m_level = 0;
            m_loose = 0;
            m_state = State::List;
            Reset(m_above.empty() ? e : m_above[0]);
            return;
        }
        if (m_untitled && !m_spare && Counted(text, m_texts))
            if (const Element row = RowOf(ui, e, m_texts)) m_spare = ListOf(ui, row, m_texts);
        Push(ui, e);
    }

    void ListStep(const Ui& ui) {
        const Element e = m_visited < kListNodes ? Next() : 0;
        if (!e) {   // nothing in this part: the next larger one around the title
            if (m_visited < kListNodes && m_level + 1 < m_above.size()) { m_queue.push_back(m_above[++m_level]); return; }
            if (m_loose) Take(m_loose, m_looseLevel);
            else m_state = State::NotFound;
            return;
        }
        const std::string text = ui.text(e);
        if (!text.empty()) {
            if (Counted(text, m_texts)) {
                const Element row = RowOf(ui, e, m_texts), list = ListOf(ui, row, m_texts);
                if (list) { Take(list, m_level); return; }
            } else if (!m_loose) {
                // A reward without a count, or in a language without a template: only when nothing better comes.
                int quantity = 0;
                std::string name;
                const Element row = ui.parent(e);
                if (NinjaRuneshape::ParseReward(text, m_texts.titles, m_texts.templates, quantity, name) && row && Symbols(ui, row)) {
                    m_loose = ui.parent(row);
                    m_looseLevel = m_level;
                }
            }
        }
        Push(ui, e);
    }
    void Take(Element list, size_t level) {
        m_panel.list = list;
        m_panel.gates.assign(m_above.begin() + static_cast<ptrdiff_t>((std::min)(level, m_above.size())), m_above.end());
        m_panel.window = m_panel.gates.empty() ? list : m_panel.gates.front();
        m_state = State::Found;
    }

    State m_state = State::Idle;
    std::vector<Element> m_roots, m_queue, m_above;
    std::unordered_set<Element> m_seen;
    size_t m_root = 0, m_head = 0, m_level = 0, m_looseLevel = 0;
    int m_visited = 0, m_total = 0;
    Texts m_texts;
    bool m_untitled = false;
    Element m_spare = 0, m_loose = 0, m_title = 0;
    Panel m_panel;
};

}  // namespace RunePanel
