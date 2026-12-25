// Prices a few real listed rares with the live site and compares with what their sellers ask. Usage: live <folder> <bases.txt>
#include "../market/Service.h"
#include <iostream>
using namespace Market;
int main(int, char** argv) {
    const HANDLE stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    Http http(L"www.pathofexile.com", stop);
    int calls = 0;
    const auto send = [&](const std::string& p, const std::string& b) { ++calls; return http.Ask(p, b); };
    Service sv(argv[1], argv[2], send);
    sv.SetRates({ { "chaos", 1.0 }, { "exalted", 0.05 }, { "divine", 60.0 }, { "regal", 0.01 }, { "annul", 10.0 } });
    for (int i = 0; i < 3; ++i) sv.Step();
    std::cout << "league " << sv.GetStatus().league << " ready " << sv.GetStatus().ready << " " << sv.GetStatus().problem << "\n";
    const auto pause = [&](int s) { Sleep(s * 1000); };
    std::vector<std::pair<std::shared_ptr<Item>, double>> all;
    for (const char* cat : { "weapon.bow", "accessory.ring", "armour.gloves" }) {
        const std::string q = std::string(R"({"query":{"status":{"option":"securable"},"stats":[{"type":"count","value":{"min":1},"filters":[{"id":"explicit.stat_1754445556"},{"id":"explicit.stat_4067062424"},{"id":"explicit.stat_1573130764"},{"id":"explicit.stat_709508406"},{"id":"explicit.stat_1037193709"},{"id":"explicit.stat_3336890334"}]}],"filters":{"type_filters":{"filters":{"category":{"option":")") + cat +
            R"("},"rarity":{"option":"rare"}}},"trade_filters":{"filters":{"price":{"option":"divine","min":3,"max":10}}},"misc_filters":{"filters":{"corrupted":{"option":"false"}}}}},"sort":{"price":"asc"}})";
        const Answer a = send("/api/trade2/search/poe2/" + UrlEncode(sv.GetStatus().league), q);
        const json j = json::parse(a.body, nullptr, false);
        if (a.status != 200) { std::cout << a.status << a.body.substr(0, 200) << "\n"; return 1; }
        std::string ids; for (int i = 0; i < 1 && i < static_cast<int>(j["result"].size()); ++i) ids += (i ? "," : "") + j["result"][i].get<std::string>();
        const json f = json::parse(send("/api/trade2/fetch/" + ids + "?query=" + UrlEncode(j["id"]) + "&realm=poe2", "").body, nullptr, false);
        for (const json& r : f["result"]) {
            auto it = std::make_shared<Item>(); it->base = r["item"]["baseType"]; it->rarity = Rarity::Rare;
            for (const json& m : r["item"]["explicitMods"]) { std::stringstream lines(m["description"].get<std::string>()); std::string line; std::getline(lines, line);
                Stat s; s.key = "local_?" + line; s.text = StripMarkup(line); std::vector<double> n; Template(s.text, &n); s.v0 = n.empty() ? 0 : (float)n[0]; s.v1 = n.size() > 1 ? (float)n[1] : 0; it->stats.push_back(s); }
            all.push_back({ it, r["listing"]["price"]["amount"].get<double>() });
        }
        pause(3);
    }
    const ULONGLONG t0 = GetTickCount64();
    for (auto& a : all) sv.Look(ItemKey(*a.first), a.first, Place::Inventory);
    while (sv.GetStatus().waiting && GetTickCount64() - t0 < 45000) { const auto w = sv.Step(); if (w) Sleep((DWORD)(std::min<int64_t>)(w, 5) * 1000); }
    for (auto& a : all) {
        const Price p = sv.Look(ItemKey(*a.first), a.first, Place::Inventory);
        std::cout << "\n" << a.first->base << ": seller asks " << a.second << " div; state " << (int)p.state << " estimate " << p.chaos / 60 << " div (" << p.low / 60 << " - " << p.high / 60 << "), sellers " << p.sellers << (p.sure ? " sure" : "") << "\n";
        for (auto& s : a.first->stats) std::cout << "    " << s.text << "\n";
    }
    std::cout << "\nsearches " << sv.GetStatus().searches << ", waiting " << sv.GetStatus().waiting << ", problem '" << sv.GetStatus().problem << "'\n";
}
