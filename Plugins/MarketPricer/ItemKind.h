#pragma once
// What an item is, for the switches that hide the prices of a kind: by the game's own item path, which is the same in
// every language and for a rare or renamed item. Where no path is known, by the price list's category.
#include <algorithm>
#include <cctype>
#include <string>
#include <string_view>

enum class ItemKind { Other, Waystone, Tablet, Jewel, UncutGem, Fragment, TrialKey, Currency, Socket };

inline ItemKind KindOfItem(std::string_view path, std::string_view priceCategory) {
    const auto in = [&](std::string_view folder) {
        return std::search(path.begin(), path.end(), folder.begin(), folder.end(), [](char a, char b) {
                   return std::tolower(static_cast<unsigned char>(a)) == b;
               }) != path.end();
    };
    if (priceCategory == "fragments") return ItemKind::Fragment;
    if (in("items/")) {
        // Boss keys, reliquary keys, breachstones, ...: the game keeps some of them in its currency folder.
        for (const std::string_view one : { "items/mapfragments/", "items/pinnacle/", "items/ultimatum/trialmasterkey", "pinnaclekey",
                                            "items/currency/conquerors/", "vaalatlaskey" })
            if (in(one)) return ItemKind::Fragment;
        // Djinn Barya, Inscribed Ultimatum
        if (in("items/sanctum/sanctumkey") || in("items/ultimatum/ultimatumkey") || in("items/ultimatumkey")) return ItemKind::TrialKey;
        if (in("items/gems/")) return in("uncut") ? ItemKind::UncutGem : ItemKind::Other;
        if (in("items/soulcores/")) return ItemKind::Socket;     // runes, soul cores, idols, ...
        if (in("items/maps/")) return ItemKind::Waystone;
        if (in("items/toweraugment/")) return ItemKind::Tablet;
        if (in("items/jewels/")) return ItemKind::Jewel;
        if (in("items/currency/")) return ItemKind::Currency;    // orbs, essences, omens, splinters, ...
        return ItemKind::Other;
    }
    if (priceCategory == "runes" || priceCategory == "idol" || priceCategory == "ultimatum") return ItemKind::Socket;
    if (priceCategory == "map") return ItemKind::Tablet;   // the list has its tablets there
    if (priceCategory == "uncutgems") return ItemKind::UncutGem;
    if (priceCategory == "jewel") return ItemKind::Jewel;
    for (const std::string_view one : { "currency", "essences", "ritual", "delirium", "breach", "abyss" })
        if (priceCategory == one) return ItemKind::Currency;
    return ItemKind::Other;
}
