    // ---- "Scan prices" of the stash (inside MarketPricerPlugin) -------------------------------------------
    // Nothing in the stash is searched by itself. Two buttons above the open tab, each with a key, queue every item of
    // that tab, or of all tabs, the price list does not know, but waystones; what was found before shows at once and stays.

    bool IsScanned(const PluginSDK::Inventory& inv) { return inv.Grid.Valid && (IsMerchantTab(inv.InventoryId) || inv.InventoryId == PSDK_INVENTORY_ID_GUILD_STASH || IsOwnStash(inv)); }

    void StartScan(bool everyTab) {
        bool open = false, all = false;
        for (const auto& inv : m_CachedInventories) {
            if (!IsScanned(inv) || (everyTab && !IsOwnStash(inv))) continue;   // a merchant or guild tab only by itself
            open = true;
            all = everyTab;
            m_ScanAt = { inv.Grid.GridScreenX + ImGui::GetFontSize(), inv.Grid.GridScreenY + ImGui::GetFontSize() * 3.0f };   // inside the tab: the button and the totals stand above it
            for (const auto& item : inv.Items) if (item.Address) m_Scan.insert(item.Address);
        }
        if (!open) return;   // the map device and other windows with items: the key does nothing there
        if (all) {   // the open tab first, then the others: RunTabs reads them
            m_ScanAll = true;
            m_ScanFollow = true;
            m_ScanDone.clear();
            StartTabPass();
        }
        m_ScanWasAll = all;
        m_ScanQueued = 0;
        m_ScanUntil = m_FrameNow + std::chrono::seconds(all ? 90 : 20);   // the items are read a few a frame
    }

    void RunScanKey() {
        if (!CaptureActive() && InFront()) {
            const bool down = m_ScanKey != 0 && KeyDown(m_ScanKey), downAll = m_ScanAllKey != 0 && KeyDown(m_ScanAllKey);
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
        if ((m_FrameNow >= m.readAt || !m.all) && m_Frame.marketReads < 4) {
            ReadMarketItem(m, address, english, true);
            if (m.unidentified) m.readAt = m_FrameNow + std::chrono::milliseconds(500);
        }
        if (!m.all || m.readAt == std::chrono::steady_clock::time_point{}) return {};   // on a later frame
        if (scan) {
            m_Scan.erase(address);
            if (m.item && !m_Market->Category(m.item->base).starts_with("map.waystone") && m_Market->Scan(m.key, m.item)) ++m_ScanQueued;
        }
        return m.item ? m_Market->Known(m.key) : Market::Price{};
    }

    void DrawScanButton(float x, float bottom, int inventoryId, bool own) {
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
            if (ImGui::Button((label("scan_button", m_ScanKey) + "###scan").c_str())) StartScan(false);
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
        ImGui::Checkbox(I18n::TrId("scan_show_button"), &m_ScanButton);
        changed |= ImGui::Checkbox(I18n::TrId("market_stash_all"), &m_StashAll);
        NinjaPricerText::Tooltip(I18n::Tr("market_stash_all_tip"));
        ImGui::Separator();
    }

    int m_ScanKey = VK_F6, m_ScanAllKey = VK_F7;
    bool m_ScanButton = true, m_ScanWasDown = false, m_ScanAllWasDown = false, m_ScanWasAll = false;
    int m_ScanQueued = 0;
    ImVec2 m_ScanAt{};
    std::unordered_set<uintptr_t> m_Scan;   // items of the open tab still to be read for the scan
    std::chrono::steady_clock::time_point m_ScanUntil{};
