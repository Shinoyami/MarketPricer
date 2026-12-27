    // ---- "Scan prices" of the stash (inside MarketPricerPlugin) -------------------------------------------
    // Nothing in the stash is searched by itself. Two buttons above the open tab, each with a key, queue every item of
    // that tab, or of all tabs, the price list does not know, but waystones; what was found before shows at once and stays.
    // The same for the backpack, with a button and a key of its own. All items are read at the press and wait in the
    // queue: the windows may close then.

    bool IsScanned(const PluginSDK::Inventory& inv) { return inv.Grid.Valid && (IsMerchantTab(inv.InventoryId) || inv.InventoryId == PSDK_INVENTORY_ID_GUILD_STASH || IsOwnStash(inv)); }

    // Every item of an open window at once.
    void ReadNow(const PluginSDK::Inventory& inv) {
        m_ScanNow = true;
        for (const auto& item : inv.Items) {
            if (!item.Address) continue;
            m_Scan.insert(item.Address);
            const std::string& name = GetItemLookupName(item);
            const ItemMemo* memo = name.empty() ? nullptr : DrawnItemPrice(item, name);
            const auto found = memo ? m_ItemMemo.find(item.Address) : m_ItemMemo.end();
            const bool hidden = inv.InventoryId != 1 && memo && !Everything(Market::Place::Stash) && !ShowsKind(KindOfItem(item.Path, memo->quote.price.category));
            if (found == m_ItemMemo.end() || hidden || IsListed(item.Address)) { m_Scan.erase(item.Address); continue; }
            StashPrice(found->second.market, item.Address, found->second.quote.english);
        }
        m_ScanNow = false;
    }

    void StartBag() {
        for (const auto& inv : m_CachedInventories) {
            if (!inv.Grid.Valid || inv.InventoryId != 1) continue;
            m_ScanAt = { inv.Grid.GridScreenX + ImGui::GetFontSize(), inv.Grid.GridScreenY + ImGui::GetFontSize() * 3.0f };
            if (!m_ScanAll) { m_ScanQueued = 0; m_ScanWasAll = false; m_ScanUntil = m_FrameNow + std::chrono::seconds(20); }
            ReadNow(inv);
            return;
        }
        Tell(I18n::Tr("bag_closed"), ImGui::GetIO().MousePos);
    }

    void StartScan(bool everyTab) {
        bool open = false, all = false;
        m_ScanQueued = 0;
        for (const auto& inv : m_CachedInventories) {
            if (!IsScanned(inv) || (everyTab && !IsOwnStash(inv))) continue;   // a merchant or guild tab only by itself
            open = true;
            all = everyTab;
            m_ScanAt = { inv.Grid.GridScreenX + ImGui::GetFontSize(), inv.Grid.GridScreenY + ImGui::GetFontSize() * 3.0f };   // inside the tab: the button and the totals stand above it
            ReadNow(inv);
        }
        if (!open) return;   // the map device and other windows with items: the key does nothing there
        if (all) {   // the open tab first, then the others: RunTabs reads them
            m_ScanAll = true;
            m_ScanFollow = true;
            m_ScanDone.clear();
            StartTabPass();
        }
        m_ScanWasAll = all;
        m_ScanUntil = m_FrameNow + std::chrono::seconds(all ? 90 : 20);   // the items are read a few a frame
    }

    void RunScanKey() {
        if (!CaptureActive() && InFront()) {
            const bool down = m_ScanKey != 0 && KeyDown(m_ScanKey), downAll = m_ScanAllKey != 0 && KeyDown(m_ScanAllKey), downBag = m_BagKey != 0 && KeyDown(m_BagKey);
            if (downBag && !std::exchange(m_BagWasDown, downBag)) StartBag();
            m_BagWasDown = downBag;
            if (downAll && !m_ScanAllWasDown) StartScan(true);
            else if (down && !m_ScanWasDown) StartScan(false);
            m_ScanWasDown = down;
            m_ScanAllWasDown = downAll;
        }
        if (m_ScanUntil == std::chrono::steady_clock::time_point{}) return;
        if (!m_Scan.empty() && m_FrameNow < m_ScanUntil) return;   // items of a tab closed meanwhile are given up
        m_Scan.clear();
        m_ScanAll = false;
        m_ScanUntil = {};
        std::string text = m_ScanQueued ? I18n::TrF("scan_started", { { "count", Num("%d", m_ScanQueued) } }) : std::string(I18n::Tr("scan_all_known"));
        if (m_ScanWasAll && m_ScanFollow) text += std::string("\n") + I18n::Tr("scan_follow");
        Tell(text, m_ScanAt);
    }

    // The price found for an item of the stash, which `scan` has searched when it is this one's turn.
    Market::Price StashPrice(MarketItem& m, uintptr_t address, const std::string& english) {
        const bool scan = m_Scan.count(address) != 0;
        if ((m_FrameNow >= m.readAt || !m.read || m_ScanNow) && (m_Frame.marketReads < 4 || m_ScanNow)) {
            ReadMarketItem(m, address, english);
            if (m.unidentified) m.readAt = m_FrameNow + std::chrono::milliseconds(500);
        }
        if (!m.read || m.readAt == std::chrono::steady_clock::time_point{}) return {};   // on a later frame
        const bool later = !m.item && !m.unidentified && m.readAt <= m_FrameNow + std::chrono::seconds(2);   // the program is still loading its texts
        if (scan && !later) {
            m_Scan.erase(address);
            if (m.item && !m_Market->Category(m.item->base).starts_with("map.waystone") && m_Market->Scan(m.key, m.item)) ++m_ScanQueued;
        }
        return m.item ? m_Market->Known(m.key) : Market::Price{};
    }

    void DrawScanButton(float x, float bottom, int inventoryId, bool own, bool backpack) {
        if (!m_ScanButton || !m_Market) return;
        const Market::Status st = m_Market->GetStatus();
        const auto label = [](const char* id, int key) { return std::string(I18n::Tr(id)) + (key ? " (" + NinjaPricerHotkeys::KeyName(key) + ")" : std::string()); };
        std::string text;
        if (st.scanning) {
            text = I18n::TrF("scan_left", { { "count", Num("%zu", st.scanning) } });
            if (st.nextIn >= 20) text += ", " + I18n::TrF("scan_next", { { "minutes", Num("%lld", static_cast<long long>(st.nextIn / 60)) }, { "seconds", Num("%02lld", static_cast<long long>(st.nextIn % 60)) } });
        }
        m_OverlayInputWanted = true;   // the game keeps every click beside the button
        ctx()->Overlay.SetWantsOverlayInput(true);
        ImGui::SetNextWindowPos({ x, bottom }, ImGuiCond_Always, { 0.0f, 1.0f });
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize, ImVec2(1.0f, 1.0f));
        if (ImGui::Begin(("###marketpricer_scan" + std::to_string(inventoryId)).c_str(), nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav))
        {
            if (backpack) {
                const bool controller = ctx()->Gamepad.GetState().ControllerUi == 1;
                const std::string first = controller && m_FirstPad ? std::string(I18n::Tr("first_button")) + " (" + Market::Pad::Name(m_FirstPad) + ")" : label("first_button", m_FirstKey);
                if (ImGui::Button((first + "###first").c_str())) { m_FirstClickedUntil = m_FrameNow + std::chrono::seconds(10); m_FirstButtonAt = { x, bottom }; m_FirstRestsOn = 0; }
                ImGui::SameLine(0.0f, ImGui::GetFontSize() * 0.4f);
                if (ImGui::Button((label("bag_button", m_BagKey) + "###bag").c_str())) StartBag();
            } else if (ImGui::Button((label("scan_button", m_ScanKey) + "###scan").c_str())) StartScan(false);
            if (own) {
                ImGui::SameLine(0.0f, ImGui::GetFontSize() * 0.4f);
                if (ImGui::Button((label("scan_button_all", m_ScanAllKey) + "###scan_all").c_str())) StartScan(true);
            }
            if (!text.empty()) {
                ImGui::SameLine(0.0f, ImGui::GetFontSize() * 0.6f);
                ImGui::AlignTextToFramePadding();
                ImGui::TextUnformatted(text.c_str());
            }
        }
        ImGui::End();
        ImGui::PopStyleVar(3);
    }

    void DrawScanSettings(bool& changed) {
        ImGui::SeparatorText(I18n::Tr("scan_title"));
        ImGui::TextWrapped("%s", I18n::Tr("scan_about"));
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(I18n::Tr("scan_button"));
        ImGui::SameLine();
        DrawHotkeyButton("scan", m_ScanKey, I18n::Tr("scan_key_tip"));
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(I18n::Tr("scan_button_all"));
        ImGui::SameLine();
        DrawHotkeyButton("scan_all", m_ScanAllKey, I18n::Tr("scan_key_tip"));
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(I18n::Tr("bag_button"));
        ImGui::SameLine();
        DrawHotkeyButton("bag", m_BagKey, I18n::Tr("bag_key_tip"));
        ImGui::Checkbox(I18n::TrId("scan_show_button"), &m_ScanButton);
        changed |= ImGui::Checkbox(I18n::TrId("market_stash_all"), &m_StashAll);
        NinjaPricerText::Tooltip(I18n::Tr("market_stash_all_tip"));
        ImGui::Separator();
    }

    int m_ScanKey = VK_F6, m_ScanAllKey = VK_F7, m_BagKey = VK_F9;
    bool m_ScanButton = true, m_ScanWasDown = false, m_ScanAllWasDown = false, m_ScanWasAll = false, m_BagWasDown = false;
    bool m_ScanNow = false;   // reads all of a window in this frame
    int m_ScanQueued = 0;
    ImVec2 m_ScanAt{};
    std::unordered_set<uintptr_t> m_Scan;   // items of the open tab still to be read for the scan
    std::chrono::steady_clock::time_point m_ScanUntil{};
