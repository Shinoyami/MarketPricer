    // ---- Every tab of the player's own stash (inside MarketPricerPlugin) -------------------------------------
    // The game loads a tab when it is opened and keeps its items until the next login, also while another is shown. While the stash is open they are gone
    // through again and again, a few items a frame: for the worth of all tabs, and for a scan of the whole stash.

    // The game's own numbers of its inventories: the stash tabs come after all fixed ones. Seen in the game: 165 to 183.
    static constexpr int kFirstStashTab = 165, kLastStashTab = 9999;
    bool IsStashTab(int inventoryId) const { return (inventoryId >= kFirstStashTab && inventoryId <= kLastStashTab) || m_OwnIds.count(inventoryId) != 0; }

    // The list of the game that holds the items of an open window: the window may have a number of its own.
    const PluginSDK::Inventory* ListOf(const PluginSDK::Inventory& open) const {
        for (const auto& item : open.Items) {
            if (!item.Address) continue;
            for (const auto& inv : m_CachedInventories) {
                if (&inv == &open || inv.Grid.Valid) continue;
                for (const auto& other : inv.Items) if (other.Address == item.Address) return &inv;
            }
            return nullptr;
        }
        return nullptr;
    }

    void StartTabPass() {
        m_TabPass.clear();
        m_TabAt = m_TabItem = 0;
        m_TabKept.clear();
        std::unordered_set<uintptr_t> been;
        const auto add = [&](const PluginSDK::Inventory& inv) {
            bool fresh = inv.Items.empty();
            for (const auto& item : inv.Items) fresh |= been.insert(item.Address).second;
            if (fresh) m_TabPass.push_back(inv);
        };
        for (const auto& inv : m_CachedInventories) {   // the open one first: it is searched first
            if (!inv.Grid.Valid || !IsOwnStash(inv)) continue;
            const PluginSDK::Inventory* list = ListOf(inv);
            if (inv.InventoryId < 0) m_OwnIds.insert(inv.InventoryId);
            if (list && list->InventoryId < 0) m_OwnIds.insert(list->InventoryId);
            add(list ? *list : inv);
        }
        for (const auto& inv : m_CachedInventories) if (!inv.Grid.Valid && IsStashTab(inv.InventoryId)) add(inv);
        if (m_ScanFollow)   // tabs opened after the scan began belong to it too
            for (const auto& inv : m_TabPass) for (const auto& item : inv.Items) if (item.Address && m_ScanDone.insert(item.Address).second) m_Scan.insert(item.Address);
    }

    // False: not yet, on a later frame.
    bool KeepItem(const PluginSDK::InventoryItem& item) {
        const std::string& name = GetItemLookupName(item);
        if (name.empty()) { m_Scan.erase(item.Address); return true; }
        const ItemMemo* memo = DrawnItemPrice(item, name);
        if (!memo) return false;
        const PluginSDK::PriceResult& price = memo->quote.price;
        const bool known = IsListed(item.Address);
        Market::Kept keep;
        keep.place = StableHash(std::to_string(item.SlotX) + ',' + std::to_string(item.SlotY) + '\n' + name);
        keep.rolls = memo->market.rolls;
        keep.at = item.Address;
        keep.stack = (std::max)(1, item.StackCount);
        if (known) keep.chaos = price.chaos;
        const auto found = m_ItemMemo.find(item.Address);
        if (known || found == m_ItemMemo.end() || !(Everything(Market::Place::Stash) || ShowsKind(KindOfItem(item.Path, price.category)))) m_Scan.erase(item.Address);   // not searched
        else {
            MarketItem& read = found->second.market;
            Market::Price market = StashPrice(read, item.Address, memo->quote.english);
            if (read.readAt == std::chrono::steady_clock::time_point{}) return false;
            keep.rolls = read.rolls;
            if (read.item) keep.key = read.key;
            if (memo->rarity == 3) ByName(market, price);
            if (market.state == Market::State::Priced || market.chaos > 0) keep.chaos = market.chaos;
        }
        m_TabKept.push_back(keep);
        return true;
    }

    void RunTabs() {
        if (m_FrameNow - m_StashSeenAt > std::chrono::seconds(3)) m_ScanFollow = false;
        // A search of all tabs goes on with the stash closed: the game keeps the items of the tabs it has loaded.
        if (!m_ScanAll && (m_FrameNow - m_StashSeenAt > std::chrono::milliseconds(500) || (!m_ShowTotals && !m_ScanFollow))) { m_TabPass.clear(); return; }
        if (m_TabPass.empty()) {
            if (!m_ScanAll && m_FrameNow - m_TabNotedAt < std::chrono::seconds(1)) return;
            m_TabNotedAt = m_FrameNow;
            StartTabPass();
        }
        for (int left = 60; m_TabAt < m_TabPass.size();) {
            const PluginSDK::Inventory& inv = m_TabPass[m_TabAt];
            for (; m_TabItem < inv.Items.size(); ++m_TabItem, m_TabTries = 0) {
                if (left-- <= 0) return;
                if (!KeepItem(inv.Items[m_TabItem]) && ++m_TabTries < 200) return;   // one that never can be read holds nothing up
            }
            if (m_ShowTotals) m_Tabs.See(std::move(m_TabKept), IsStashTab(inv.InventoryId) ? inv.InventoryId : 0);
            m_TabKept.clear();
            m_TabItem = 0;
            ++m_TabAt;
        }
        m_TabPass.clear();
        if (m_ScanAll || m_ScanFollow) { m_ScanAll = false; m_Scan.clear(); }
        m_TabNotedAt = m_FrameNow;
    }

    std::vector<PluginSDK::Inventory> m_TabPass;   // as they were when this round began
    size_t m_TabAt = 0, m_TabItem = 0;
    int m_TabTries = 0;
    std::vector<Market::Kept> m_TabKept;
    std::unordered_set<int> m_OwnIds;   // tabs with other numbers, seen open in the stash
    bool m_ScanFollow = false;          // until the stash closes, tabs opened now are scanned too
    std::unordered_set<uintptr_t> m_ScanDone;
    bool m_ScanAll = false;             // this round is a scan of the whole stash
