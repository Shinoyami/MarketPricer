// The item whose tooltip the game shows, by the game's own record of it: with a controller there is no cursor to go by.
// Every element of the interface knows its manager, and the manager knows the element with the tooltip and the one
// that is selected. These places move with game patches, so whatever is found must be one of the items on the screen.
#pragma once

#include <cstdint>
#include <cstring>
#include <functional>
#include <vector>

namespace Market {

struct Hover {
    using Read = std::function<bool(uintptr_t at, void* to, size_t size)>;
    using Known = std::function<bool(uintptr_t item)>;
    static constexpr uint32_t kManager = 0x90, kTooltipOwner = 0x850, kHovered = 0x770, kItem = 0x4E0, kChildren = 0x10, kParent = 0xB8;
    static constexpr size_t kManagerSize = 0x1000;

    uintptr_t item = 0;   // 0: not found
    int place = -1;       // where in the manager it was

    // `search`: look through the whole manager when the two places name no item on the screen.
    static Hover Find(uintptr_t root, const Read& read, const Known& known, bool search) {
        const auto sane = [](uintptr_t p) { return p > 0x10000 && p < 0x7FFFFFFFFFFFull && p % 8 == 0; };
        const auto ptr = [&](uintptr_t at) { uintptr_t p = 0; return read(at, &p, sizeof(p)) && sane(p) ? p : uintptr_t{ 0 }; };
        const auto carried = [&](uintptr_t element) { uintptr_t p = 0; return read(element + kItem, &p, sizeof(p)) && p && known(p) ? p : uintptr_t{ 0 }; };
        // On the element itself, on the cells around it, or on a small child.
        const auto itemOf = [&](uintptr_t element) -> uintptr_t {
            uintptr_t up = element;
            for (int i = 0; i < 4 && up; ++i, up = ptr(up + kParent)) if (const uintptr_t p = carried(up)) return p;
            uintptr_t kids[2]{};
            if (!read(element + kChildren, kids, sizeof(kids)) || !sane(kids[0]) || kids[1] <= kids[0] || kids[1] - kids[0] > 16 * 8) return 0;
            for (uintptr_t at = kids[0]; at < kids[1]; at += 8) if (const uintptr_t kid = ptr(at)) if (const uintptr_t p = carried(kid)) return p;
            return 0;
        };
        const uintptr_t manager = root ? ptr(root + kManager) : 0;
        if (!manager) return {};
        for (const uint32_t place : { kTooltipOwner, kHovered })
            if (const uintptr_t element = ptr(manager + place)) if (const uintptr_t p = itemOf(element)) return { p, static_cast<int>(place) };
        if (!search) return {};
        // Moved by a patch, or another one for the controller: one item only, or it is a guess.
        Hover found;
        uintptr_t block[64];
        for (size_t at = 0; at < kManagerSize; at += sizeof(block)) {
            if (!read(manager + at, block, sizeof(block))) break;
            for (size_t i = 0; i < 64; ++i) {
                if (!sane(block[i])) continue;
                const uintptr_t p = carried(block[i]);
                if (!p || p == found.item) continue;
                if (found.item) return {};
                found = { p, static_cast<int>(at + i * 8) };
            }
        }
        return found;
    }
};

}  // namespace Market
