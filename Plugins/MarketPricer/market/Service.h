// The background price checker: a queue of items, one worker, one trade search at a time.
//
// The drawing thread calls Look() for what it shows and gets an answer at once: the price, "waiting", or
// nothing. The worker takes the most useful item of the queue, waits as long as the site's limits ask, and
// keeps every price in a file per league.
#pragma once

#include "Check.h"
#include "Http.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <ctime>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <tuple>

namespace Market {

// Where an item is seen; the lower, the sooner it is searched.
enum class Place : int { Ritual = 0, Shop = 1, Expedition = 2, Inventory = 3, Ground = 4, Stash = 5 };

struct Settings {
    std::string league;          // "" = the current softcore league
    int  hours = 0;              // a price is searched again after this; 0 = only when asked
    int  gap = 3;                // seconds from the end of one item to the start of the next, at least
    int  share = 80;             // percent of the site's limits this plugin may use
    bool enabled = true;
    SearchOptions search;
};

struct Status {
    size_t waiting = 0, prices = 0, scanning = 0;   // scanning: of those waiting, the ones of a stash scan
    int64_t nextIn = 0;          // seconds until the next search may start
    int searches = 0;            // since the start
    bool ready = false;          // the site's tables are loaded
    std::string league, problem, current;
    std::vector<std::string> leagues;
    Limiter::Hours hours;        // the site's limit over hours
};

// The player's own search from the price check window.
struct CheckResult {
    enum State { None, Waiting, Done, Failed } state = None;
    std::vector<Offer> offers;       // the cheapest, in the site's order
    std::optional<Estimate> worth;
    int total = 0;
    int status = 0;                  // of the answer that failed; 0 = no answer
    int64_t readyAt = 0;             // when the site's limits let it start
    std::string address;             // the search on the site
    bool noFree = false;             // nobody sells one with the empty prefixes and suffixes: searched without them
};

inline std::string UrlEncode(const std::string& s) {
    std::string out;
    for (const unsigned char c : s) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') out += static_cast<char>(c);
        else { char b[4]; std::snprintf(b, sizeof(b), "%%%02X", c); out += b; }
    }
    return out;
}

inline std::optional<std::string> ReadWhole(const std::filesystem::path& p) {
    std::ifstream f(p, std::ios::binary);
    if (!f) return std::nullopt;
    return std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
}
// Whole or not at all: a crash while writing leaves the old file.
inline bool WriteWhole(const std::filesystem::path& p, const std::string& text) {
    std::error_code ec;
    std::filesystem::create_directories(p.parent_path(), ec);
    std::filesystem::path part = p;
    part += L".tmp";
    {
        std::ofstream f(part, std::ios::binary | std::ios::trunc);
        if (!f || !f.write(text.data(), static_cast<std::streamsize>(text.size())) || !f.flush()) return false;
    }
    return MoveFileExW(part.c_str(), p.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
}

class Service {
public:
    using Send = std::function<Answer(const std::string& path, const std::string& body)>;
    using Clock = std::function<int64_t()>;

    // `send` and `clock` are replaced in the tests.
    Service(std::filesystem::path folder, std::filesystem::path bases, Send send = {}, Clock clock = {})
        : m_folder(std::move(folder)), m_send(std::move(send)), m_clock(std::move(clock)) {
        std::ifstream in(bases);
        m_bases.Load(in);
        std::ifstream weapons(bases.parent_path() / "weapons.txt");
        m_weapons.Load(weapons);
        std::ifstream rolls(bases.parent_path() / "rolls.txt");
        for (std::string line; std::getline(rolls, line);) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            const size_t tab = line.find('\t');
            if (!line.empty() && line[0] != '#') {
                Roll& r = m_rolls[line.substr(0, tab)];
                if (tab == std::string::npos) continue;
                const bool same = line[tab + 1] == '=';
                (same ? r.value : r.width) = std::strtof(line.c_str() + tab + (same ? 2 : 1), nullptr);
            }
        }
        std::ifstream lines(bases.parent_path() / "lines.txt");
        m_lines.Load(lines);
        std::ifstream drawn(bases.parent_path() / "drawn.txt");
        m_drawn.Load(drawn);
        if (const auto saved = ReadWhole(m_folder / "limits.json")) {
            const json j = json::parse(*saved, nullptr, false);
            if (j.is_object()) {
                if (j.contains("search")) m_searchLimit.Load(j["search"], Now());
                if (j.contains("fetch")) m_fetchLimit.Load(j["fetch"], Now());
            }
        }
    }
    ~Service() { Stop(); }
    Service(const Service&) = delete;
    Service& operator=(const Service&) = delete;

    void Start() {
        if (m_thread.joinable()) return;
        ResetEvent(m_stop);
        m_quit = false;
        m_thread = std::thread([this] { Loop(); });
    }
    void Stop() {
        {
            std::lock_guard lock(m_mutex);
            m_quit = true;
        }
        SetEvent(m_stop);
        m_wake.notify_all();
        if (m_thread.joinable()) m_thread.join();
        SaveAll(true);
    }

    void Configure(const Settings& s) {
        {
            std::lock_guard lock(m_mutex);
            m_settings = s;
            m_weak.clear();   // judged by the settings before
        }
        m_wake.notify_all();
    }
    // Chaos value of the site's currency codes, from the program's prices.
    void SetRates(std::map<std::string, double> chaosOf) {
        std::lock_guard lock(m_mutex);
        m_rates = std::move(chaosOf);
    }
    // The list has no value for these: which notable or keystone it is differs from copy to copy.
    static bool Varies(std::string_view key) { return Has(key, "passive_hash") || Has(key, "grants_notable_hash") || Has(key, "keystone_hash"); }
    // Whether every copy of a unique has this modifier (its id in the game) alike, and how far apart its rolls are.
    // A corruption can change what is alike: then it is a roll too.
    void Rolls(const std::string& mod, bool corrupted, Stat& s) const {   // the list never changes after the start
        const auto it = m_rolls.find(mod);
        s.fixed = it != m_rolls.end() ? it->second.width < 0 && !(it->second.value == 0 && Varies(s.key)) && !(corrupted && it->second.value != 0 && std::fabs(s.v0 - it->second.value) > 0.5f) : s.implicit;   // an implicit the list has not only shows something
        s.width = it == m_rolls.end() ? -1.0f : s.fixed ? -1.0f : (std::max)(0.0f, it->second.width);
        if (Cultivated(mod)) Cultivate(s);
    }
    // What a Vaal Cultivation Orb put there: no other copy needs to have it.
    static bool Cultivated(std::string_view mod) { return mod.starts_with("UniqueMutatedVaal"); }
    static void Cultivate(Stat& s) { if (s.fixed) { s.fixed = false; s.drawn = true; s.width = 0; } }
    // The lines this copy of a unique has and another may lack.
    void MarkDrawn(Item& item) const { m_drawn.Mark(item); }   // the list never changes after the start
    // A modifier with more than its first line, or null.
    const std::vector<LineTable::Line>* Lines(const std::string& mod) const { return m_lines.Find(mod); }   // never changes after the start
    bool KnowsBases() const { return m_bases.Size() > 0; }
    std::string Category(const std::string& base) const { return m_bases.Category(base); }   // never changes after the start

    // The price of an item on the screen. Queues it when it has none or an old one: the old one shows meanwhile.
    Price Look(uint64_t key, const std::shared_ptr<const Item>& item, Place place) {
        const int64_t now = Now();
        std::lock_guard lock(m_mutex);
        const Price* known = m_cache.Find(key);
        if (known && !Cache::Stale(*known, now, m_settings.hours)) return *known;
        if (const auto weak = m_weak.find(key); weak != m_weak.end() && (weak->second || !item || !item->all)) return { State::Weak };
        if (item) {
            auto it = m_queue.find(key);
            if (it == m_queue.end() && m_settings.enabled && m_queue.size() < 1500) {
                it = m_queue.emplace(key, Job{ item }).first;
                it->second.since = now;
                m_wake.notify_one();
            }
            if (it != m_queue.end()) {
                if (now - it->second.seen > 5 || place < it->second.place) it->second.place = place;
                it->second.seen = now;
                if (item->all && !it->second.item->all) it->second.item = item;   // seen first where the rules count
                if (!known) return { State::Waiting };
            }
        }
        return known ? *known : Price{};
    }
    // The player wants this one now: before everything else waiting, the last one asked for first. Also with the
    // background search off. False: its price is not a minute old.
    bool First(uint64_t key, const std::shared_ptr<const Item>& item) {
        {
            const int64_t now = Now();
            std::lock_guard lock(m_mutex);
            if (const Price* known = m_cache.Find(key); known && now - known->time < 60) return false;
            m_weak.erase(key);
            m_failures.erase(key);
            const auto [it, fresh] = m_queue.try_emplace(key, Job{ item });
            if (fresh) it->second.since = now;
            it->second.item = item;
            it->second.seen = now;
            it->second.first = ++m_firsts;
            m_ownAt = 0;
        }
        m_wake.notify_all();
        return true;
    }
    // Asked for with the whole stash tab: searched in its turn, however long that takes and with the background search
    // off too. False: it has a price already, which is asked for again only when it is older than the hours the site
    // counts its searches over.
    bool Scan(uint64_t key, const std::shared_ptr<const Item>& item) {
        {
            const int64_t now = Now();
            std::lock_guard lock(m_mutex);
            if (const Price* known = m_cache.Find(key); known && !Cache::Stale(*known, now, 6)) return false;
            m_weak.erase(key);
            const auto [it, fresh] = m_queue.try_emplace(key, Job{ item });
            if (fresh) it->second.since = now;
            it->second.item = item;
            it->second.seen = now;
            it->second.scan = true;
        }
        m_wake.notify_all();
        return true;
    }
    // What is known of an item, without asking for it.
    Price Known(uint64_t key) {
        std::lock_guard lock(m_mutex);
        m_pricesWanted = true;
        if (const Price* known = m_cache.Find(key)) return *known;
        return m_queue.count(key) ? Price{ State::Waiting } : Price{};
    }
    // Why there is no price, when the site refused every search for it; "" otherwise.
    std::string Failure(uint64_t key) const { std::lock_guard lock(m_mutex); const auto it = m_failures.find(key); return it == m_failures.end() ? std::string() : it->second; }
    // What the site refused since the last call, for the log.
    std::vector<std::string> TakeLog() { std::lock_guard lock(m_mutex); return std::exchange(m_log, {}); }
    bool IsFirst(uint64_t key) const { std::lock_guard lock(m_mutex); const auto it = m_queue.find(key); return it != m_queue.end() && it->second.first; }
    // The form of the price check window; nothing before the site's tables are there, which this asks for.
    std::optional<CheckForm> Form(const Item& item, double percentBelow) {
        std::lock_guard lock(m_mutex);
        m_tablesWanted = true;
        if (!m_table.Loaded()) { m_wake.notify_all(); return std::nullopt; }
        return MakeForm(item, m_bases.Category(item.base), m_table, m_weapons.Find(item.base), percentBelow, m_settings.search.emptySlots, m_settings.search.runeSockets);
    }
    // Before everything else waiting. A new one replaces the one before. `plain`: what to search when nobody sells such a one.
    void Check(std::string body, std::string plain = {}) {
        {
            std::lock_guard lock(m_mutex);
            m_check = {};
            m_check.state = CheckResult::Waiting;
            m_checkPlain = plain == body ? std::string() : std::move(plain);
            m_checkBody = std::move(body);
            ++m_checkId;
            m_ownAt = 0;
        }
        m_wake.notify_all();
    }
    void DropCheck() { std::lock_guard lock(m_mutex); m_check = {}; m_checkBody.clear(); m_checkPlain.clear(); ++m_checkId; }
    CheckResult Checked() const { std::lock_guard lock(m_mutex); return m_check; }
    int64_t Time() const { return Now(); }

    // Searched again when it is seen next.
    void Forget() {
        std::lock_guard lock(m_mutex);
        m_cache.Clear();
        m_weak.clear();
        m_queue.clear();
        m_dirty = true;
        ++m_revision;
    }
    void ClearQueue(bool scan = false) {   // `scan`: what the player asked for too
        std::lock_guard lock(m_mutex);
        std::erase_if(m_queue, [&](const auto& e) { return scan || (!e.second.scan && !e.second.first); });
    }
    uint64_t Revision() const { std::lock_guard lock(m_mutex); return m_revision; }

    Status GetStatus() const {
        const int64_t now = Now();
        std::lock_guard lock(m_mutex);
        Status s;
        s.waiting = m_queue.size();
        s.prices = m_cache.Size();
        s.scanning = static_cast<size_t>(std::count_if(m_queue.begin(), m_queue.end(), [](const auto& e) { return e.second.scan; }));
        s.nextIn = (std::max<int64_t>)(0, m_nextAt - now);
        s.searches = m_searches;
        s.ready = m_table.Loaded();
        s.league = m_league;
        s.leagues = m_leagues;
        s.problem = m_problem;
        s.current = m_current;
        s.hours = m_hours;
        return s;
    }

    // One piece of work, at most one search with its listings. Returns the seconds to wait before the next.
    int64_t Step() {
        const int64_t now = Now();
        Settings set;
        std::map<std::string, double> rates;
        {
            std::lock_guard lock(m_mutex);
            set = m_settings;
            rates = m_rates;
        }
        bool unsaved;
        {
            std::lock_guard lock(m_mutex);
            unsaved = m_dirty;
        }
        m_searchLimit.SetShare(set.share);
        const Limiter::Hours hours = m_searchLimit.OfHours(now);
        { std::lock_guard lock(m_mutex); m_hours = hours; }
        if (unsaved) SaveAll(false);   // cleared prices too, without a search after them
        m_searchLimit.SetShare(set.share);
        m_fetchLimit.SetShare(set.share);
        std::string check;
        uint64_t checkId;
        bool tables, first, scan, saved;
        {
            std::lock_guard lock(m_mutex);
            check = m_checkBody;
            checkId = m_checkId;
            tables = m_tablesWanted && !m_table.Loaded();
            saved = m_pricesWanted && m_league.empty();   // the saved prices show with the search off too
            first = std::any_of(m_queue.begin(), m_queue.end(), [](const auto& e) { return e.second.first != 0; });
            scan = std::any_of(m_queue.begin(), m_queue.end(), [](const auto& e) { return e.second.scan; });
        }
        if (!set.enabled && check.empty() && !tables && !first && !scan && !saved) return Next(now, 5);
        if (const int64_t wait = Prepare(set, now)) return Next(now, wait);
        if (!check.empty()) {
            const int64_t wait = OwnWait(now, set.share);
            if (wait > 0) {
                std::lock_guard lock(m_mutex);
                if (checkId == m_checkId) m_check.readyAt = now + wait;
                m_nextAt = now + wait;
                return wait;
            }
            RunCheck(checkId, check, rates);
            m_last = Now();
            SaveAll(false);
            return Next(m_last, 0);
        }
        if (!set.enabled && !first && !scan) return Next(now, 5);
        {
            std::lock_guard lock(m_mutex);
            // Dropped items picked up or left behind long ago are nobody's question any more.
            std::erase_if(m_queue, [&](const auto& e) { return !e.second.first && !e.second.scan && now - e.second.seen > (e.second.place == Place::Ground ? 60 : 3600); });
            if (m_queue.empty()) { m_problem.clear(); m_nextAt = 0; return 1; }
        }
        if (rates.empty()) return Next(now, 2);   // no prices of the currencies yet
        if (now < m_pauseUntil) return Next(now, m_pauseUntil - now);
        if (first) {
            if (const int64_t wait = OwnWait(now, set.share); wait > 0) return Next(now, wait);
        } else if (const int64_t wait = (std::max)({ m_searchLimit.WaitSeconds(now), m_fetchLimit.WaitSeconds(now), m_last + set.gap - now }); wait > 0)
            return Next(now, wait);

        uint64_t key = 0;
        Job job;
        if (!Pick(now, key, job)) return Next(now, 1);
        const bool known = m_types.Knows(*job.item);
        const Search search = !known ? Search{ {}, {}, true } : BuildSearch(*job.item, m_bases.Category(job.item->base), m_table, set.search, m_weapons.Find(job.item->base));
        if (search.weak) {
            std::lock_guard lock(m_mutex);
            m_weak[key] = job.item->all;
            // Asked for without the rules meanwhile: that is still to be searched.
            if (const auto queued = m_queue.find(key); queued != m_queue.end() && queued->second.item->all == job.item->all) m_queue.erase(queued);
            ++m_revision;
            return 0;   // cost no request
        }
        const size_t stage = (std::min)(static_cast<size_t>(job.stage), search.wider.size());
        {
            std::lock_guard lock(m_mutex);
            m_current = Label(*job.item);
        }
        Run(key, job, stage ? search.wider[stage - 1] : search.body, stage < search.wider.size(), rates, search.freeFirst);
        {
            std::lock_guard lock(m_mutex);
            m_current.clear();
        }
        bool done;   // a wider search for the same item needs no pause, only what the site allows
        {
            std::lock_guard lock(m_mutex);
            const auto it = m_queue.find(key);
            done = it == m_queue.end() || it->second.stage == job.stage || it->second.failures != job.failures;
        }
        if (done) m_last = Now();
        SaveAll(false);
        return Next(Now(), 0);
    }

    static std::string Label(const Item& i) { return i.name.empty() || i.name == i.base ? i.base : i.name + ", " + i.base; }

private:
    struct Job {
        std::shared_ptr<const Item> item;
        Place place = Place::Stash;
        int64_t seen = 0, since = 0;
        int stage = 0;        // how many searches found nothing: the next is that much wider
        int failures = 0;
        int promise = -1;
        bool scan = false;    // of a stash scan
        uint64_t first = 0;   // asked for by the player: the highest number was the last
    };

    // With the lock held: a search of the player's to start now, not one that waits for the site.
    bool CheckReady() const { return (m_ownAt <= Now() && (!m_checkBody.empty() || std::any_of(m_queue.begin(), m_queue.end(), [](const auto& e) { return e.second.first != 0; }))) || (m_tablesWanted && !m_table.Loaded() && !std::exchange(m_tablesAsked, true)); }

    // The player waits for this one: it may use what the background leaves free, and needs no pause after the last.
    int64_t OwnWait(int64_t now, int share) {
        m_searchLimit.SetShare(100);
        m_fetchLimit.SetShare(100);
        const int64_t wait = (std::max)({ m_searchLimit.WaitSeconds(now), m_fetchLimit.WaitSeconds(now), m_pauseUntil - now });
        m_searchLimit.SetShare(share);
        m_fetchLimit.SetShare(share);
        return wait;
    }

    int64_t Now() const { return m_clock ? m_clock() : static_cast<int64_t>(std::time(nullptr)); }
    int64_t Next(int64_t now, int64_t wait) {
        std::lock_guard lock(m_mutex);
        m_nextAt = now + wait;
        return wait;
    }

    void Loop() {
        if (!m_send) {
            m_http = std::make_unique<Http>(L"www.pathofexile.com", m_stop);
            m_send = [this](const std::string& path, const std::string& body) { return m_http->Ask(path, body); };
            m_ownSend = true;
        }
        std::unique_lock lock(m_mutex);
        while (!m_quit) {
            const uint64_t asked = m_firsts + m_checkId;
            m_ownAt = 0;
            lock.unlock();
            const int64_t wait = Step();
            lock.lock();
            // Not again before that time, unless the player has asked for another one meanwhile.
            if (wait > 0 && asked == m_firsts + m_checkId) m_ownAt = Now() + wait;
            if (m_quit) break;
            // At most 5 s at a time: a change of the settings must not wait for the site.
            if (wait > 0) m_wake.wait_for(lock, std::chrono::seconds((std::min<int64_t>)(wait, 5)), [this] { return m_quit.load() || CheckReady(); });
        }
        lock.unlock();
        if (m_ownSend) { m_send = {}; m_ownSend = false; }
        m_http.reset();
    }

    // The site's stat list and leagues, and the prices of the league. 0 when all is there.
    int64_t Prepare(const Settings& set, int64_t now) {
        // A list of the site: from the file while it is a day old at most, else loaded anew; an old one is better
        // than none.
        const auto list = [&](SiteList& l, bool loaded, auto&& load) -> int64_t {
            if (loaded && now < l.until) return 0;
            const auto file = m_folder / (std::string(l.name) + ".json"), stamp = m_folder / (std::string(l.name) + ".time");
            if (!loaded) {
                const auto saved = ReadWhole(file), at = ReadWhole(stamp);
                if (saved && load(*saved)) {
                    loaded = true;
                    l.until = (at ? std::strtoll(at->c_str(), nullptr, 10) : 0) + 86400;
                    if (now < l.until) return 0;
                }
            }
            if (now < l.retry) return loaded ? 0 : l.retry - now;
            const Answer a = m_send(std::string("/api/trade2/data/") + l.name, "");
            if (a.ok && a.status == 200 && load(a.body)) {
                WriteWhole(file, a.body);
                WriteWhole(stamp, std::to_string(now));
                l.until = now + 86400;
                l.tries = 0;
                return 0;
            }
            l.retry = now + Backoff(l.tries++, a);
            if (loaded) return 0;
            Problem("The trade site's item data could not be loaded", a);
            return l.retry - now;
        };
        if (const int64_t wait = list(m_statList, m_table.Loaded(), [this](const std::string& t) { return LoadTable(t); })) return wait;
        if (const int64_t wait = list(m_typeList, m_types.Loaded(), [this](const std::string& t) { return LoadTypes(t); })) return wait;
        if (now >= m_leaguesUntil) {
            const Answer a = m_send("/api/trade2/data/leagues", "");
            std::vector<std::string> found;
            const json j = a.ok && a.status == 200 ? json::parse(a.body, nullptr, false) : json();
            if (j.is_object() && j.contains("result") && j["result"].is_array())
                for (const json& l : j["result"])
                    if (l.is_object() && l.value("realm", json("")) == json("poe2") && l.contains("id") && l["id"].is_string()) found.push_back(l["id"]);
            m_leaguesUntil = now + (found.empty() ? Backoff(m_leagueTries++, a) : 3 * 3600);
            if (!found.empty()) {
                m_leagueTries = 0;
                std::lock_guard lock(m_mutex);
                m_leagues = std::move(found);
            } else if (m_league.empty() && set.league.empty()) {
                Problem("The leagues could not be loaded", a);
            }
        }
        std::string league = set.league;
        {
            std::lock_guard lock(m_mutex);
            if (!m_leagues.empty() && std::find(m_leagues.begin(), m_leagues.end(), league) == m_leagues.end()) league = m_leagues.front();
        }
        if (league.empty()) return (std::max<int64_t>)(1, m_leaguesUntil - now);
        if (league != m_league) {
            SaveAll(true);
            const auto saved = ReadWhole(CacheFile(league));
            std::lock_guard lock(m_mutex);
            m_league = league;
            m_cache.Clear();
            if (saved) m_cache.Load(*saved, league);
            m_cache.Prune(now, m_settings.hours > 0 ? 14 : 36500);
            // A scan asked for before the saved prices were there needs only what they lack.
            std::erase_if(m_queue, [&](const auto& e) { const Price* known = m_cache.Find(e.first); return !e.second.first && (!e.second.scan || (known && !Cache::Stale(*known, now, 6))); });
            ++m_revision;
        }
        return 0;
    }

    bool LoadTypes(const std::string& body) {
        TypeTable t;
        if (!t.Load(body)) return false;
        std::lock_guard lock(m_mutex);
        m_types = std::move(t);
        m_weak.clear();
        return true;
    }
    bool LoadTable(const std::string& body) {
        StatTable t;
        if (!t.Load(body)) return false;
        std::lock_guard lock(m_mutex);
        m_table = std::move(t);
        m_weak.clear();
        return true;
    }

    // The most useful item: what is on the screen first, then its place, then how good it looks.
    bool Pick(int64_t now, uint64_t& key, Job& job) {
        std::lock_guard lock(m_mutex);
        const auto rank = [&](Job& j) {
            if (j.promise < 0) j.promise = Promise(*j.item, m_table);
            return std::tuple{ j.first ? ~j.first : ~uint64_t{ 0 }, now - j.seen > 5, static_cast<int>(j.place), j.failures, -j.stage, -j.promise, j.since };
        };
        auto best = m_queue.end();
        for (auto it = m_queue.begin(); it != m_queue.end(); ++it)
            if (best == m_queue.end() || rank(it->second) < rank(best->second)) best = it;
        if (best == m_queue.end()) return false;
        key = best->first;
        job = best->second;
        return true;
    }

    void Run(uint64_t key, const Job& job, const std::string& body, bool canRelax, const std::map<std::string, double>& rates, bool freeFirst) {
        const std::string league = m_league;
        m_searchLimit.Sent(Now());
        const Answer a = m_send("/api/trade2/search/poe2/" + UrlEncode(league), body);
        Limits(m_searchLimit, a);
        {
            std::lock_guard lock(m_mutex);
            ++m_searches;
        }
        if (a.ok && a.status == 400) {
            // The site does not take this search (a stat it does not know): asking again changes nothing.
            if (canRelax) { Stage(key); return; }
            return Finish(key, job, { State::NoListings });
        }
        const json j = a.ok && a.status == 200 ? json::parse(a.body, nullptr, false) : json();
        if (!j.is_object() || !j.contains("result") || !j["result"].is_array() || !j.contains("id") || !j["id"].is_string())
            return Failed(key, a, canRelax);
        std::string ids;
        int n = 0;
        for (const json& id : j["result"]) {
            if (!id.is_string() || n == 10) continue;
            ids += (n++ ? "," : "") + UrlEncode(id.get<std::string>());
        }
        // One or two copies of a unique with such rolls may ask anything: those with a little less say more.
        if (n < 3 && canRelax && job.item->rarity == Rarity::Unique) { m_errors = 0; Stage(key); return; }
        if (!n) {
            m_errors = 0;
            if (canRelax) { Stage(key); return; }
            return Finish(key, job, { State::NoListings });
        }
        m_fetchLimit.Sent(Now());
        const Answer f = m_send("/api/trade2/fetch/" + ids + "?query=" + UrlEncode(j["id"].get<std::string>()) + "&realm=poe2", "");
        Limits(m_fetchLimit, f);
        const json r = f.ok && f.status == 200 ? json::parse(f.body, nullptr, false) : json();
        if (!r.is_object() || !r.contains("result") || !r["result"].is_array()) return Failed(key, f, false);
        std::vector<Listing> listings;
        for (const json& e : r["result"]) {
            if (!e.is_object() || !e.contains("listing") || !e["listing"].is_object()) continue;
            const json& l = e["listing"];
            if (!l.contains("price") || !l["price"].is_object()) continue;
            const json& p = l["price"];
            if (!p.contains("amount") || !p["amount"].is_number() || !p.contains("currency") || !p["currency"].is_string()) continue;
            Listing one{ p["amount"], p["currency"], {} };
            if (l.contains("account") && l["account"].is_object() && l["account"].contains("name") && l["account"]["name"].is_string())
                one.account = l["account"]["name"];
            listings.push_back(std::move(one));
        }
        m_errors = 0;
        const auto e = EstimatePrice(listings, rates);
        if (!e) return Finish(key, job, { State::NoListings });
        Price price{ State::Priced, e->chaos, e->low, e->high, e->sellers, e->sure && job.stage == 0, job.stage > (freeFirst ? 1 : 0) };
        price.noFree = freeFirst && job.stage > 0;
        Finish(key, job, price);
    }

    void RunCheck(uint64_t id, const std::string& body, const std::map<std::string, double>& rates) {
        CheckResult out;
        const auto finish = [&](CheckResult::State state, const Answer& a) {
            out.state = state;
            out.status = a.ok ? a.status : 0;
            std::lock_guard lock(m_mutex);
            if (id != m_checkId) return;   // another one was asked for meanwhile
            if (a.ok && a.status == 429) { m_check.readyAt = Now() + 1; return; }   // stays, and starts when the site lets it
            out.noFree = m_check.noFree;
            m_check = std::move(out);
            m_checkBody.clear();
            m_checkPlain.clear();
        };
        const std::string league = m_league;
        m_searchLimit.Sent(Now());
        const Answer a = m_send("/api/trade2/search/poe2/" + UrlEncode(league), body);
        Limits(m_searchLimit, a);
        {
            std::lock_guard lock(m_mutex);
            ++m_searches;
        }
        const json j = a.ok && a.status == 200 ? json::parse(a.body, nullptr, false) : json();
        if (!j.is_object() || !j.contains("result") || !j["result"].is_array() || !j.contains("id") || !j["id"].is_string()) return finish(CheckResult::Failed, a);
        const std::string query = UrlEncode(j["id"].get<std::string>());
        out.address = "https://www.pathofexile.com/trade2/search/poe2/" + UrlEncode(league) + "/" + query;
        if (j.contains("total") && j["total"].is_number_integer()) out.total = j["total"];
        std::string ids;
        int n = 0;
        for (const json& one : j["result"]) if (one.is_string() && n < 10) ids += (n++ ? "," : "") + UrlEncode(one.get<std::string>());
        if (!n) {
            {
                std::lock_guard lock(m_mutex);
                if (id == m_checkId && !m_checkPlain.empty()) {   // once more, as soon as the site's limits let it
                    m_checkBody = std::exchange(m_checkPlain, {});
                    m_check.noFree = true;
                    return;
                }
            }
            return finish(CheckResult::Done, a);
        }
        m_fetchLimit.Sent(Now());
        const Answer f = m_send("/api/trade2/fetch/" + ids + "?query=" + query + "&realm=poe2", "");
        Limits(m_fetchLimit, f);
        const json r = f.ok && f.status == 200 ? json::parse(f.body, nullptr, false) : json();
        if (!r.is_object() || !r.contains("result") || !r["result"].is_array()) return finish(CheckResult::Failed, f);
        std::vector<Listing> listings;
        for (const json& e : r["result"]) {
            if (!e.is_object() || !e.contains("listing") || !e["listing"].is_object()) continue;
            const json& l = e["listing"];
            if (!l.contains("price") || !l["price"].is_object()) continue;
            const json& p = l["price"];
            if (!p.contains("amount") || !p["amount"].is_number() || !p.contains("currency") || !p["currency"].is_string()) continue;
            Offer o;
            o.amount = p["amount"];
            o.currency = p["currency"];
            if (l.contains("account") && l["account"].is_object() && l["account"].contains("name") && l["account"]["name"].is_string()) o.account = l["account"]["name"];
            if (l.contains("indexed") && l["indexed"].is_string()) o.listed = ReadTime(l["indexed"]);
            if (e.contains("item") && e["item"].is_object() && e["item"].contains("ilvl") && e["item"]["ilvl"].is_number_integer()) o.itemLevel = e["item"]["ilvl"];
            if (const auto rate = rates.find(o.currency); rate != rates.end()) o.chaos = static_cast<float>(o.amount * rate->second);
            listings.push_back({ o.amount, o.currency, o.account });
            out.offers.push_back(std::move(o));
        }
        out.worth = EstimatePrice(listings, rates);
        finish(CheckResult::Done, f);
    }

    void Finish(uint64_t key, const Job& job, Price p) {
        p.time = Now();
        p.label = Label(*job.item);
        std::lock_guard lock(m_mutex);
        m_problem.clear();
        m_cache.Put(key, std::move(p));
        m_queue.erase(key);
        m_dirty = true;
        ++m_revision;
    }
    void Stage(uint64_t key) {
        std::lock_guard lock(m_mutex);
        if (const auto it = m_queue.find(key); it != m_queue.end()) ++it->second.stage;
    }
    void Failed(uint64_t key, const Answer& a, bool canRelax) {
        if (m_quit) return;
        if (a.status != 429) m_pauseUntil = Now() + Backoff(m_errors++, a);
        Problem(a.status == 429 ? "The trade site asks to wait" : "The trade site did not answer", a);
        std::lock_guard lock(m_mutex);
        const auto it = m_queue.find(key);
        if (it == m_queue.end() || a.status == 429) return;
        m_log.push_back(Label(*it->second.item) + ": " + (a.ok ? std::to_string(a.status) + " " + a.body.substr(0, 300) : "no answer"));
        // A search the site can not do now, it may never: the next try asks for less.
        if (++it->second.failures < 5) { if (canRelax && a.ok) ++it->second.stage; return; }
        m_failures[key] = m_problem;
        m_queue.erase(it);
        ++m_revision;
    }
    static int64_t Backoff(int tries, const Answer& a) {
        const int64_t after = std::strtoll(a.Header("retry-after").c_str(), nullptr, 10);
        return std::clamp<int64_t>((std::max)(after, int64_t{ 15 } << (std::min)(tries, 5)), 15, 3600);
    }
    void Limits(Limiter& limit, const Answer& a) {
        const int64_t now = Now();
        std::stringstream rules(a.Header("x-rate-limit-rules"));
        std::string limits, states;
        for (std::string r; std::getline(rules, r, ',');) {
            for (char& c : r) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            std::erase(r, ' ');
            const std::string l = a.Header("x-rate-limit-" + r), s = a.Header("x-rate-limit-" + r + "-state");
            if (!l.empty()) limits += (limits.empty() ? "" : ",") + l;
            if (!s.empty()) states += (states.empty() ? "" : ",") + s;
        }
        if (!limits.empty()) limit.Update(limits, states, now);
        if (a.status == 429) {
            const int64_t after = std::strtoll(a.Header("retry-after").c_str(), nullptr, 10);
            limit.Block(now, after > 0 ? after + 1 : 60);
        }
    }
    void Problem(const std::string& text, const Answer& a) {
        std::lock_guard lock(m_mutex);
        m_problem = a.status ? text + " (" + std::to_string(a.status) + ")" : text;
    }

    std::filesystem::path CacheFile(const std::string& league) const {
        std::string name = league;
        for (char& c : name) if (!std::isalnum(static_cast<unsigned char>(c)) || static_cast<unsigned char>(c) > 127) c = '_';
        char h[16];
        std::snprintf(h, sizeof(h), "_%08x", Murmur2(league.data(), league.size(), 1));
        return m_folder / ("prices_" + name + h + ".json");
    }
    void SaveAll(bool force) {
        const int64_t now = Now();
        std::string prices, league;
        {
            std::lock_guard lock(m_mutex);
            if (!force && now - m_saved < 30) return;
            m_saved = now;
            if (m_dirty && !m_league.empty()) {
                league = m_league;
                prices = m_cache.Save(m_league);
                m_dirty = false;
            }
        }
        if (!prices.empty() && !WriteWhole(CacheFile(league), prices)) {
            std::lock_guard lock(m_mutex);
            m_dirty = true;
        }
        WriteWhole(m_folder / "limits.json", json{ { "search", m_searchLimit.Save() }, { "fetch", m_fetchLimit.Save() } }.dump());
    }

    std::filesystem::path m_folder;
    Send m_send;
    Clock m_clock;
    bool m_ownSend = false;
    BaseTable m_bases;
    WeaponTable m_weapons;
    struct Roll { float width = -1, value = 0; };   // -1: the same on every copy, `value` of the game's own
    std::unordered_map<std::string, Roll> m_rolls;
    LineTable m_lines;
    DrawnTable m_drawn;
    HANDLE m_stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    std::unique_ptr<Http> m_http;
    std::thread m_thread;

    mutable std::mutex m_mutex;   // what both threads touch, down to the blank line
    std::condition_variable m_wake;
    std::atomic<bool> m_quit = false;
    Settings m_settings;
    std::map<std::string, double> m_rates;
    std::unordered_map<uint64_t, Job> m_queue;
    std::unordered_map<uint64_t, std::string> m_failures;   // given up: why
    std::vector<std::string> m_log;
    std::unordered_map<uint64_t, bool> m_weak;   // true: even without the rules nothing to search for. Never saved: judged by the current rules only
    Cache m_cache;
    StatTable m_table;
    TypeTable m_types;
    std::vector<std::string> m_leagues;
    std::string m_league, m_problem, m_current;
    uint64_t m_revision = 1;
    CheckResult m_check;
    std::string m_checkBody, m_checkPlain;   // still to be searched; and what to search when it finds nothing
    uint64_t m_checkId = 0, m_firsts = 0;
    int64_t m_ownAt = 0;         // when to try again what the player asked for
    bool m_pricesWanted = false, m_tablesWanted = false;
    mutable bool m_tablesAsked = false;
    int64_t m_nextAt = 0, m_saved = 0;
    Limiter::Hours m_hours;
    int m_searches = 0;
    bool m_dirty = false;

    // The worker's own.
    Limiter m_searchLimit{ { { 5, 10 }, { 15, 60 }, { 30, 300 }, { 600, 21600 } } };
    Limiter m_fetchLimit{ { { 12, 4 }, { 16, 12 }, { 50, 300 }, { 1000, 21600 } } };
    struct SiteList { const char* name; int64_t until = 0, retry = 0; int tries = 0; };
    SiteList m_statList{ "stats" }, m_typeList{ "items" };
    int64_t m_last = 0, m_pauseUntil = 0, m_leaguesUntil = 0;
    int m_errors = 0, m_leagueTries = 0;
};

}  // namespace Market
