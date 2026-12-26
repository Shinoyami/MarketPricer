// All values of an item's modifiers. The SDK tells the first two of each; a few modifiers have more, so they are read
// from the item itself: entity -> component names -> "Mods" -> the five lists. The game changes such places with its
// patches, so nothing is believed that does not check out: the component must name the item as its owner, and the
// modifiers found must be the ones the program tells.
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace Market {

struct ModValues { std::string id; std::vector<float> values; };

// `read(address, buffer, size)`: false when the memory can not be read. Empty when it is not to be believed.
template <class Read>
std::vector<ModValues> ReadModValues(uintptr_t item, const Read& read) {
    struct Span { uint64_t first = 0, last = 0, end = 0; };
    struct Named { uint64_t name = 0; int32_t index = 0, pad = 0; };
    const auto sane = [](const Span& s, size_t size, size_t most) {
        return s.first >= 0x10000 && s.last >= s.first && s.end >= s.last && s.last < 0x7FFFFFFFFFFFull && (s.last - s.first) % size == 0 && (s.last - s.first) / size <= most;
    };
    uint64_t details = 0, lookup = 0, part = 0, owner = 0;
    Span parts, names;
    if (item < 0x10000 || !read(item + 0x08, &details, sizeof(details)) || details < 0x10000 || !read(item + 0x10, &parts, sizeof(parts)) || !sane(parts, 8, 64) ||
        !read(static_cast<uintptr_t>(details + 0x28), &lookup, sizeof(lookup)) || lookup < 0x10000 || !read(static_cast<uintptr_t>(lookup + 0x28), &names, sizeof(names)) ||
        !sane(names, sizeof(Named), 64) || names.first == names.last)
        return {};
    std::vector<Named> all(static_cast<size_t>((names.last - names.first) / sizeof(Named)));
    if (!read(static_cast<uintptr_t>(names.first), all.data(), all.size() * sizeof(Named))) return {};
    for (const Named& n : all) {
        char name[5]{};
        if (n.name < 0x10000 || !read(static_cast<uintptr_t>(n.name), name, sizeof(name))) return {};
        if (std::memcmp(name, "Mods", 5) != 0) continue;
        if (n.index < 0 || static_cast<uint64_t>(n.index) >= (parts.last - parts.first) / 8 || !read(static_cast<uintptr_t>(parts.first + 8ull * static_cast<uint64_t>(n.index)), &part, sizeof(part))) return {};
        break;
    }
    if (part < 0x10000 || !read(static_cast<uintptr_t>(part + 8), &owner, sizeof(owner)) || owner != item) return {};
    constexpr size_t kSize = 0x40;
    std::vector<ModValues> out;
    for (size_t list = 0; list < 5; ++list) {
        Span mods;
        if (!read(static_cast<uintptr_t>(part + 0xA0 + list * 0x18), &mods, sizeof(mods))) return {};
        if (mods.first == mods.last) continue;
        if (!sane(mods, kSize, 32)) return {};
        for (uint64_t at = mods.first; at < mods.last; at += kSize) {
            unsigned char raw[kSize]{};
            Span values;
            uint64_t row = 0, text = 0;
            if (!read(static_cast<uintptr_t>(at), raw, sizeof(raw))) return {};
            std::memcpy(&values, raw, sizeof(values));
            std::memcpy(&row, raw + 0x28, sizeof(row));
            char16_t id[96]{};
            if (row < 0x10000 || !read(static_cast<uintptr_t>(row), &text, sizeof(text)) || text < 0x10000) return {};
            for (size_t i = 0; i + 1 < 96; ++i)   // a letter at a time: the text may end where the memory does
                if (!read(static_cast<uintptr_t>(text + 2 * i), &id[i], 2) || !id[i]) { id[i] = 0; break; }
            ModValues m;
            for (const char16_t c : id) { if (!c) break; if (c >= 128) return {}; m.id += static_cast<char>(c); }
            if (sane(values, 4, 16) && values.last > values.first) {
                std::vector<int32_t> v(static_cast<size_t>((values.last - values.first) / 4));
                if (!read(static_cast<uintptr_t>(values.first), v.data(), v.size() * 4)) return {};
                for (const int32_t one : v) m.values.push_back(static_cast<float>(one));
            }
            out.push_back(std::move(m));
        }
    }
    return out;
}

}  // namespace Market
