    // ---- "Search this item first" (inside MarketPricerPlugin) --------------------------------------------
    // A key or controller button puts the hovered or selected item before all others that wait for the trade site.

    void Tell(const std::string& text, ImVec2 at) { m_FirstText = text; m_FirstTextAt = at; m_FirstTextUntil = m_FrameNow + std::chrono::milliseconds(2500); }

#ifdef MARKET_TEST_SITE   // the tests press no real keys
    static uint32_t Told(const char* name) { char t[16]{}; GetEnvironmentVariableA(name, t, sizeof(t)); return static_cast<uint32_t>(std::strtoul(t, nullptr, 0)); }
    static bool KeyDown(int key) { return Told("MARKET_TEST_KEY") == static_cast<uint32_t>(key); }
    uint32_t PadDown() { return Told("MARKET_TEST_PAD"); }
    static bool InFront() { return true; }   // nor bring a window to the front
#else
    static bool KeyDown(int key) { return (GetAsyncKeyState(key) & 0x8000) != 0; }
    uint32_t PadDown() { return m_Pad.Read(); }
    bool InFront() { return IsGameWindowFocused(); }
#endif

    // The item asked for is searched: says so when nobody sells one with its free prefixes and suffixes.
    void TellFirst() {
        if (!m_FirstAsked || !m_Market || m_Market->IsFirst(m_FirstAsked)) return;
        const uint64_t key = std::exchange(m_FirstAsked, 0);
        if (const std::string why = m_Market->Failure(key); !why.empty()) Tell(why, m_FirstAskedAt);
        else if (m_Market->Known(key).noFree) Tell(I18n::Tr("check_no_free"), m_FirstAskedAt);
    }

    void RunFirstKey() {
        if (!CaptureActive() && !m_PadChoosing && InFront()) {
            const bool down = m_FirstKey != 0 && KeyDown(m_FirstKey);
            const bool pad = m_FirstPad != 0 && m_Pad.Pressed(PadDown(), m_FirstPad);
            if ((down && !std::exchange(m_FirstWasDown, down)) || pad) {
                m_FirstLookUntil = m_FrameNow + std::chrono::milliseconds(900);
                m_FirstAt = ImGui::GetIO().MousePos;
            }
            m_FirstWasDown = down;
        }
        TellFirst();
        if (m_Market) for (const std::string& line : m_Market->TakeLog()) ctx()->Log.Warn(("[MarketPricer] Trade site: " + line).c_str());
        RunFirstButton();
        if (m_FirstLookUntil == std::chrono::steady_clock::time_point{}) return;
        if (FindFirst()) m_FirstLookUntil = {};
        else if (m_FrameNow > m_FirstLookUntil) {
            m_FirstLookUntil = {};
            const ImVec2 screen = ImGui::GetIO().DisplaySize;
            const bool cursor = ctx()->Gamepad.GetState().ControllerUi != 1 && m_FirstAt.x >= 0 && m_FirstAt.y >= 0 && m_FirstAt.x < screen.x && m_FirstAt.y < screen.y;
            LogMiss("Search first");
            Tell(I18n::Tr("first_no_item"), cursor ? m_FirstAt : ImVec2(screen.x * 0.4f, screen.y * 0.2f));
        }
    }

    // After a click on the button: the item the cursor rests on next.
    void RunFirstButton() {
        if (m_FrameNow > m_FirstClickedUntil) { m_FirstRestsOn = 0; return; }
        ImVec2 corner{};
        const ImVec2 cursor = ImGui::GetIO().MousePos;
        const PluginSDK::InventoryItem* item = HoveredItem(cursor, corner);
        const uintptr_t at = item ? item->Address : 0;
        if (at != std::exchange(m_FirstRestsOn, at)) m_FirstRestsSince = m_FrameNow;
        if (!at) { Tell(I18n::Tr("first_hover"), m_FirstButtonAt); return; }
        if (m_FrameNow - m_FirstRestsSince < std::chrono::milliseconds(500)) return;
        m_FirstClickedUntil = {};
        m_FirstAt = cursor;
        m_FirstLookUntil = m_FrameNow + std::chrono::milliseconds(900);
    }

    // For the program's log: why a key found no item.
    void LogMiss(const char* what) {
        size_t grids = 0;
        for (const auto& inv : m_CachedInventories) grids += inv.Grid.Valid;
        const auto st = ctx()->Prices.GetStatus();
        ctx()->Log.Warn((std::string("[MarketPricer] ") + what + ": no item found (" + m_FirstFound + ", " + std::to_string(grids) + " open grids of " + std::to_string(m_CachedInventories.size()) +
            " inventories, prices " + (st.loaded ? "loaded" : "not loaded") + (m_Guarding ? ", slow frames" : "") + (HiddenByHoldHotkey() ? ", hidden by the hold key" : "") + ")").c_str());
    }

    // The item under the cursor; with a controller, or when the cursor is on none, the one whose tooltip shows.
    const PluginSDK::InventoryItem* HoveredItem(ImVec2 cursor, ImVec2& corner) {
        std::unordered_map<uintptr_t, std::pair<const PluginSDK::InventoryItem*, ImVec2>> open;
        const PluginSDK::InventoryItem* under = nullptr;
        const bool controller = ctx()->Gamepad.GetState().ControllerUi == 1;
        for (const auto& inv : m_CachedInventories) {
            if (!inv.Grid.Valid) continue;
            for (const auto& item : inv.Items) {
                ImVec2 min, max;
                if (!item.Address || !ItemRect(inv, item, min, max)) continue;
                open.try_emplace(item.Address, &item, min);
                if (!under && cursor.x >= min.x && cursor.y >= min.y && cursor.x < max.x && cursor.y < max.y) { under = &item; corner = min; }
            }
        }
        if (under && !controller) return under;
        const Market::Hover h = Market::Hover::Find(ctx()->Ui.GetUiRoot(), [this](uintptr_t at, void* to, size_t size) { return ctx()->Memory.Read(at, to, size); },
                                                    [&](uintptr_t item) { return open.count(item) != 0; }, controller);
        char place[16];
        std::snprintf(place, sizeof(place), "0x%X", h.place);
        m_FirstFound = std::string(controller ? "controller, " : "mouse, ") + std::to_string(open.size()) + " items, " + (h.item ? place : "none");
        if (!h.item) return under;   // the game speaks of a controller, but the cursor lies on an item
        corner = open[h.item].second;
        return open[h.item].first;
    }

    // True when the press is answered; false: look again on the next frame.
    bool FindFirst() {
        ImVec2 corner{};
        const PluginSDK::InventoryItem* item = m_Market ? HoveredItem(m_FirstAt, corner) : nullptr;
        if (!item) return false;
        const std::string name = GetItemLookupName(*item);
        const ItemMemo* memo = name.empty() ? nullptr : DrawnItemPrice(*item, name);
        const auto found = memo ? m_ItemMemo.find(item->Address) : m_ItemMemo.end();
        if (found == m_ItemMemo.end()) return false;
        const ItemQuote& quote = found->second.quote;
        if (IsListed(item->Address)) { Tell(I18n::Tr("first_listed"), corner); return true; }
        MarketItem& read = found->second.market;
        ReadMarketItem(read, item->Address, quote.english);
        if (read.unidentified) { Tell(I18n::Tr("check_unidentified"), corner); return true; }
        if (!read.item) return false;
        m_First.insert(item->Address);
        const bool asked = m_Market->First(read.key, read.item);
        Tell(I18n::Tr(asked ? "first_next" : "first_fresh"), corner);
        m_FirstAsked = asked ? read.key : 0;
        m_FirstAskedAt = corner;
        return true;
    }

    void DrawFirstText() {
        if (m_FirstText.empty()) return;
        if (m_FrameNow > m_FirstTextUntil) { m_FirstText.clear(); return; }
        const ImVec2 size = ImGui::CalcTextSize(m_FirstText.c_str()), screen = ImGui::GetIO().DisplaySize;
        const float pad = ImGui::GetFontSize() * 0.35f;
        const ImVec2 at{ std::clamp(m_FirstTextAt.x, pad, (std::max)(pad, screen.x - size.x - pad)), std::clamp(m_FirstTextAt.y - size.y - pad * 2, pad, (std::max)(pad, screen.y - size.y - pad)) };
        ImDrawList* dl = ImGui::GetForegroundDrawList();
        dl->AddRectFilled({ at.x - pad, at.y - pad }, { at.x + size.x + pad, at.y + size.y + pad }, IM_COL32(0, 0, 0, 225), 3.0f);
        dl->AddRect({ at.x - pad, at.y - pad }, { at.x + size.x + pad, at.y + size.y + pad }, IM_COL32(255, 200, 80, 200), 3.0f);
        dl->AddText(at, IM_COL32(255, 230, 170, 255), m_FirstText.c_str());
    }

    void DrawFirstSettings() {
        using PluginSDK::I18n::KitText;
        ImGui::SeparatorText(I18n::Tr("first_title"));
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(I18n::Tr("first_key"));
        ImGui::SameLine();
        DrawHotkeyButton("first", m_FirstKey, I18n::Tr("first_key_tip"));
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(I18n::Tr("first_pad"));
        ImGui::SameLine();
        if (m_PadChoosing) {
            if (const uint32_t chosen = m_Pad.Chosen(PadDown())) { m_FirstPad = chosen; m_PadChoosing = false; m_Pad.Pressed(chosen, chosen); SaveSettings(); }
            else if (GetTickCount64() > m_PadChoosingUntil) m_PadChoosing = false;
        }
        const std::string text = m_PadChoosing ? (m_Pad.Choosing() ? Market::Pad::Name(m_Pad.Choosing()) : std::string(I18n::Tr("first_pad_wait"))) : m_FirstPad ? Market::Pad::Name(m_FirstPad) : std::string(I18n::Tr("first_pad_none"));
        const float width = (std::max)(ImGui::GetFontSize() * 7.0f, ImGui::CalcTextSize(text.c_str()).x + ImGui::GetStyle().FramePadding.x * 2.0f);
        if (PluginUi::SubtleButton((text + "###first_pad").c_str(), ImVec2(width, 0.0f))) { m_PadChoosing = true; m_PadChoosingUntil = GetTickCount64() + 10000; m_Pad.Choose(); }
        PluginUi::Tip(I18n::Tr("first_pad_tip"));
        ImGui::SameLine();
        ImGui::BeginDisabled(m_FirstPad == 0);
        if (PluginUi::SubtleButton((std::string(KitText("plugin_kit_clear", "Clear")) + "###first_pad_clear").c_str())) { m_FirstPad = 0; m_PadChoosing = false; SaveSettings(); }
        ImGui::EndDisabled();
        ImGui::Separator();
    }

    int m_FirstKey = VK_F5;
    uint32_t m_FirstPad = Market::Pad::kDefault;
    Market::Pad m_Pad;
    bool m_FirstWasDown = false, m_PadChoosing = false;
    ULONGLONG m_PadChoosingUntil = 0;
    ImVec2 m_FirstAt{}, m_FirstTextAt{};
    std::string m_FirstText, m_FirstFound;   // told beside the item; how it was found, for the Debug tab
    std::chrono::steady_clock::time_point m_FirstLookUntil{}, m_FirstTextUntil{};
    std::chrono::steady_clock::time_point m_FirstClickedUntil{}, m_FirstRestsSince{};
    uintptr_t m_FirstRestsOn = 0;
    ImVec2 m_FirstButtonAt{};
    uint64_t m_FirstAsked = 0;   // still to be told about
    ImVec2 m_FirstAskedAt{};
    std::unordered_set<uintptr_t> m_First;   // asked for by the player: searched and shown whatever the options say
