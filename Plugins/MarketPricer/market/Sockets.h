// How many rune sockets an item has. The SDK has no call for it, so it is read from the item itself: entity ->
// component names -> "Sockets". The game changes such places with its patches, so nothing is believed that does not
// check out: the component must name the item as its owner, and the two places that hold the count must agree.
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <vector>

namespace Market {

// `read(address, buffer, size)`: false when the memory can not be read. Nothing when the count is not known.
template <class Read>
std::optional<int> RuneSockets(uintptr_t item, const Read& read) {
    struct Span { uint64_t first = 0, last = 0, end = 0; };
    struct Named { uint64_t name = 0; int32_t index = 0, pad = 0; };
    const auto sane = [](const Span& s, size_t size, size_t most) {
        return s.first >= 0x10000 && s.last >= s.first && s.end >= s.last && s.last < 0x7FFFFFFFFFFFull && (s.last - s.first) % size == 0 &&
               (s.last - s.first) / size <= most;
    };
    uint64_t details = 0, lookup = 0;
    Span parts, names;
    if (item < 0x10000 || !read(item + 0x08, &details, sizeof(details)) || details < 0x10000 || !read(item + 0x10, &parts, sizeof(parts)) ||
        !sane(parts, 8, 64) || !read(static_cast<uintptr_t>(details + 0x28), &lookup, sizeof(lookup)) || lookup < 0x10000 ||
        !read(static_cast<uintptr_t>(lookup + 0x28), &names, sizeof(names)) || !sane(names, sizeof(Named), 64) || names.first == names.last)
        return std::nullopt;
    std::vector<Named> all(static_cast<size_t>((names.last - names.first) / sizeof(Named)));
    if (!read(static_cast<uintptr_t>(names.first), all.data(), all.size() * sizeof(Named))) return std::nullopt;
    for (const Named& n : all) {
        char name[8]{};
        if (n.name < 0x10000 || !read(static_cast<uintptr_t>(n.name), name, sizeof(name))) return std::nullopt;
        if (std::memcmp(name, "Sockets", 8) != 0) continue;
        if (n.index < 0 || static_cast<uint64_t>(n.index) >= (parts.last - parts.first) / 8) return std::nullopt;
        uint64_t part = 0;
        unsigned char raw[0x78]{};
        if (!read(static_cast<uintptr_t>(parts.first + 8ull * static_cast<uint64_t>(n.index)), &part, sizeof(part)) || part < 0x10000 ||
            !read(static_cast<uintptr_t>(part), raw, sizeof(raw)))
            return std::nullopt;
        uint64_t owner = 0;
        int32_t kinds[6]{};
        Span bytes;
        std::memcpy(&owner, raw + 0x08, sizeof(owner));
        std::memcpy(kinds, raw + 0x18, sizeof(kinds));
        std::memcpy(&bytes, raw + 0x60, sizeof(bytes));
        if (owner != item || bytes.last < bytes.first || bytes.last - bytes.first > 6 || (bytes.first != bytes.last && bytes.first < 0x10000)) return std::nullopt;
        int count = 0;
        for (const int32_t kind : kinds) {
            if (kind < 0 || kind > 16) return std::nullopt;
            count += kind != 0;
        }
        if (static_cast<uint64_t>(count) != bytes.last - bytes.first) return std::nullopt;
        return count;
    }
    return 0;   // an item that can have none
}

}  // namespace Market
