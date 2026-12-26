    // ---- The price check window (inside MarketPricerPlugin) ---------------------------------------------
    // The shortcut opens it for the item under the cursor or selected with the controller: its modifiers to tick and bound, and what sellers ask
    // for the like. Nothing is sent to the game, not even a copy command: the item is read like the priced ones.

    void OpenCheck() {
        m_CheckLookUntil = m_FrameNow + std::chrono::milliseconds(900);   // the open panels may still have to be read
        m_CheckAt = ImGui::GetIO().MousePos;
    }
    void CloseCheck() {
        m_CheckOpen = false;
        m_CheckMissed.clear();
        m_CheckMissedAt = {};
        m_CheckItem.reset();
        m_CheckForm.reset();
        m_CheckBox.clear();
        if (m_Market) m_Market->DropCheck();
    }
    void StartCheck() {
        CommitBox();
        if (m_Market && m_CheckForm) m_Market->Check(Market::ComposeCheck(*m_CheckForm, m_CheckStatus), Market::ComposeCheck(*m_CheckForm, m_CheckStatus, false));
        m_CheckAsked = true;
    }

    // Where an item of an open grid lies; false when it is scrolled out of view.
    static bool ItemRect(const PluginSDK::Inventory& inv, const PluginSDK::InventoryItem& item, ImVec2& min, ImVec2& max) {
        if (item.ScreenValid) {
            min = { item.ScreenX, item.ScreenY };
            max = { min.x + item.ScreenW, min.y + item.ScreenH };
            return item.ScreenW > 0.0f;
        }
        if (inv.Grid.CellSize < 1.0f) return false;
        min = { inv.Grid.GridScreenX + item.SlotX * inv.Grid.CellSize, inv.Grid.GridScreenY + item.SlotY * inv.Grid.CellSize };
        max = { min.x + item.Width * inv.Grid.CellSize, min.y + item.Height * inv.Grid.CellSize };
        return true;
    }

    // The item under the cursor or selected with the controller, once it can be read. True when the search for it is over.
    bool FindCheckItem() {
        ImVec2 corner{};
        const PluginSDK::InventoryItem* item = HoveredItem(m_CheckAt, corner);
        if (!item) return false;
        const std::string name = GetItemLookupName(*item);
        const ItemMemo* memo = name.empty() ? nullptr : DrawnItemPrice(*item, name);
        if (!memo) return false;   // read on one of the next frames
        const bool known = IsListed(item->Address, Market::Place::Stash);
        const float chaos = known || (memo->quote.price.found && memo->rarity == 3) ? memo->quote.price.chaos : 0.0f;
        const std::string english = memo->quote.english;
        MarketItem read;
        ReadMarketItem(read, item->Address, english, true, true);
        if (read.unidentified) { CloseCheck(); m_CheckOpen = true; m_CheckMissed = I18n::Tr("check_unidentified"); return true; }
        if (!read.item) return false;
        CloseCheck();
        m_CheckOpen = true;
        m_CheckItem = read.item;
        m_CheckListPrice = chaos;
        m_CheckAsked = false;
        return true;
    }

    // Before the overlay is drawn: the keys pressed since the last frame, and the item they ask for.
    void RunCheckKeys() {
        const bool usable = m_CheckKey != 0 && Market::Keys::Allowed(m_CheckKey, m_CheckMods) && !CaptureActive() && IsGameWindowFocused();
        m_Keys.Want({ usable ? m_CheckKey : 0, usable ? m_CheckMods : 0u, usable && m_CheckOpen, usable && m_CheckOpen && !m_CheckBox.empty() });
        for (const int key : m_Keys.Take()) {
            if (key == Market::Keys::kOpen) OpenCheck();
            else if (key == VK_ESCAPE) { if (m_CheckBox.empty()) CloseCheck(); else m_CheckBox.clear(); }
            else TypeInBox(key);
        }
        if (m_CheckLookUntil == std::chrono::steady_clock::time_point{}) return;
        if (FindCheckItem()) m_CheckLookUntil = {};
        else if (m_FrameNow > m_CheckLookUntil) {
            m_CheckLookUntil = {};
            const bool was = m_CheckOpen;
            if (!was) LogMiss("Price check");
            CloseCheck();   // pressed again beside the items: closes it
            if (!was) { m_CheckOpen = true; m_CheckMissed = I18n::Tr("check_no_item"); m_CheckMissedAt = m_FrameNow; }
        }
    }

    // ---- The number boxes: typed into through m_Keys, so that the game does not use its skills and flasks.
    std::optional<double>* BoxValue() {
        if (!m_CheckForm || m_CheckBox.empty()) return nullptr;
        const size_t row = static_cast<size_t>(std::atoi(m_CheckBox.c_str() + 1));
        if (row >= m_CheckForm->rows.size()) return nullptr;
        return m_CheckBox[0] == 'a' ? &m_CheckForm->rows[row].min : &m_CheckForm->rows[row].max;
    }
    void CommitBox() {
        if (std::optional<double>* value = BoxValue()) {
            char* end = nullptr;
            const double n = std::strtod(m_CheckTyped.c_str(), &end);
            if (m_CheckTyped.empty()) value->reset();
            else if (end != m_CheckTyped.c_str()) *value = n;
        }
        m_CheckBox.clear();
    }
    void EditBox(const std::string& box) {
        CommitBox();
        m_CheckBox = box;
        const std::optional<double>* value = BoxValue();
        m_CheckTyped = value && *value ? BoxText(**value) : std::string();
        m_CheckFresh = true;   // the first digit replaces what is there
    }
    void TypeInBox(int key) {
        if (m_CheckBox.empty()) return;
        if (key == VK_RETURN) { StartCheck(); return; }
        if (key == VK_TAB) {
            const int row = std::atoi(m_CheckBox.c_str() + 1);
            const bool low = m_CheckBox[0] == 'a';
            if (low) { EditBox("b" + std::to_string(row)); return; }
            for (size_t i = static_cast<size_t>(row) + 1; m_CheckForm && i < m_CheckForm->rows.size(); ++i)
                if (m_CheckForm->rows[i].valued) { EditBox("a" + std::to_string(i)); return; }
            CommitBox();
            return;
        }
        if (key == VK_DELETE) { m_CheckTyped.clear(); m_CheckFresh = false; return; }
        if (key == VK_BACK) { if (m_CheckFresh) m_CheckTyped.clear(); else if (!m_CheckTyped.empty()) m_CheckTyped.pop_back(); m_CheckFresh = false; return; }
        char c = 0;
        if (key >= '0' && key <= '9') c = static_cast<char>(key);
        else if (key >= VK_NUMPAD0 && key <= VK_NUMPAD9) c = static_cast<char>('0' + key - VK_NUMPAD0);
        else if (key == VK_DECIMAL || key == VK_OEM_PERIOD || key == VK_OEM_COMMA) c = '.';
        else if (key == VK_OEM_MINUS || key == VK_SUBTRACT) c = '-';
        if (!c) return;
        if (m_CheckFresh) { m_CheckTyped.clear(); m_CheckFresh = false; }
        if (m_CheckTyped.size() >= 8 || (c == '-' && !m_CheckTyped.empty()) || (c == '.' && Market::Has(m_CheckTyped, "."))) return;
        m_CheckTyped += c;
    }
    static std::string BoxText(double value) { char t[32]; std::snprintf(t, sizeof(t), "%.10g", value); return t; }

    void NumberBox(char side, size_t row, std::optional<double>& value, float width) {
        const std::string box = side + std::to_string(row);
        const bool editing = m_CheckBox == box;
        std::string text = editing ? m_CheckTyped : value ? BoxText(*value) : std::string(I18n::Tr(side == 'a' ? "check_min" : "check_max"));
        if (editing && !m_CheckFresh && (GetTickCount64() / 500) % 2 == 0) text += '|';
        ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(editing ? ImGuiCol_FrameBgActive : ImGuiCol_FrameBg));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImGui::GetStyleColorVec4(ImGuiCol_FrameBgHovered));
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(value || editing ? ImGuiCol_Text : ImGuiCol_TextDisabled));
        if (editing) ImGui::PushStyleColor(ImGuiCol_Border, ImGui::GetStyleColorVec4(ImGuiCol_CheckMark));
        if (editing) ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
        const bool clicked = ImGui::Button((text + "###" + box).c_str(), { width, 0.0f });
        if (editing) { ImGui::PopStyleVar(); ImGui::PopStyleColor(); }
        ImGui::PopStyleColor(3);
        const bool hovered = ImGui::IsItemHovered();
        if (clicked && !editing) EditBox(box);
        if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) { if (editing) m_CheckBox.clear(); value.reset(); }
        if (!hovered && editing && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) CommitBox();
        NinjaPricerText::Tooltip(I18n::Tr("check_box_tip"));
    }

    static std::string AgoText(int64_t seconds) {
        if (seconds < 3600) return I18n::TrF("check_minutes", { { "count", std::to_string((std::max<int64_t>)(0, seconds / 60)) } });
        if (seconds < 2 * 86400) return I18n::TrF("check_hours", { { "count", std::to_string(seconds / 3600) } });
        return I18n::TrF("check_days", { { "count", std::to_string(seconds / 86400) } });
    }

    void DrawCheckWindow() {
        if (!m_CheckOpen) return;
        if (!m_CheckMissed.empty() && m_FrameNow - m_CheckMissedAt > std::chrono::seconds(4) && !m_CheckItem) {
            if (m_CheckMissedAt != std::chrono::steady_clock::time_point{}) { CloseCheck(); m_CheckMissedAt = {}; return; }
            m_CheckMissedAt = m_FrameNow;
        }
        m_OverlayInputWanted = true;   // the game keeps every click beside the window
        ctx()->Overlay.SetWantsOverlayInput(true);
        const ImVec2 screen = ImGui::GetIO().DisplaySize;
        const float em = ImGui::GetFontSize(), width = (std::min)(em * 32.0f, screen.x * 0.9f);
        ImGui::SetNextWindowPos({ screen.x * 0.5f, screen.y * 0.12f }, ImGuiCond_FirstUseEver, { 0.5f, 0.0f });
        ImGui::SetNextWindowSizeConstraints({ width, 0.0f }, { width, screen.y * 0.85f });
        ImGui::SetNextWindowBgAlpha(0.96f);
        bool open = true;
        const std::string title = std::string(I18n::Tr("check_title")) + "###marketpricer_check";
        if (ImGui::Begin(title.c_str(), &open, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing)) DrawCheckContents(em);
        ImGui::End();
        if (!open) CloseCheck();
    }

    void DrawCheckContents(float em) {
        if (!m_CheckItem || !m_Market) { ImGui::TextWrapped("%s", m_CheckMissed.c_str()); return; }
        const Market::Item& item = *m_CheckItem;
        static constexpr ImVec4 colors[] = { { 0.85f, 0.85f, 0.85f, 1 }, { 0.53f, 0.53f, 1, 1 }, { 1, 1, 0.47f, 1 }, { 0.80f, 0.48f, 0.27f, 1 }, { 0.85f, 0.80f, 0.65f, 1 } };
        ImGui::TextColored(colors[static_cast<size_t>(item.rarity)], "%s", Market::Service::Label(item).c_str());
        if (m_CheckListPrice > 0.0f) {
            ImGui::SameLine();
            ImGui::TextDisabled("%s", I18n::TrF("check_list_price", { { "price", FormatPriceLocal(ChaosToDisplay(m_CheckListPrice, m_CachedDivineInChaos, m_CachedExaltedInChaos), m_DisplayCurrency) } }).c_str());
        }
        const Market::Status st = m_Market->GetStatus();
        if (!m_CheckForm) {
            if (auto form = m_Market->Form(item, m_MarketSettings.search.percentBelow)) m_CheckForm = std::move(*form);
            else { ImGui::TextDisabled("%s", st.problem.empty() ? I18n::Tr("check_loading") : st.problem.c_str()); return; }
            if (m_CheckAtOnce) StartCheck();
        }
        Market::CheckForm& f = *m_CheckForm;

        const auto pick = [&](const char* key, const char* tip, Market::Pick which) {
            if (ImGui::Button(I18n::TrId(key))) { m_CheckBox.clear(); Market::Tick(f, which, m_MarketSettings.search.percentBelow); }
            NinjaPricerText::Tooltip(I18n::Tr(tip));
        };
        const bool mods = std::any_of(f.rows.begin(), f.rows.end(), [](const Market::CheckRow& r) { return r.kind != Market::CheckRow::Property && r.kind != Market::CheckRow::Free; });
        if (mods) {
            pick("check_suggested", "check_suggested_tip", Market::Pick::Suggested); ImGui::SameLine();
            pick("check_exact", "check_exact_tip", Market::Pick::Exact); ImGui::SameLine();
            pick("check_none", "check_none_tip", Market::Pick::Base);
        }
        if (f.canWiden) {
            ImGui::Checkbox((I18n::TrF("check_same_base", { { "base", item.base } }) + "###check_base").c_str(), &f.sameBase);
        }
        if (item.rarity != Market::Rarity::Other && !item.corrupted) { if (f.canWiden) ImGui::SameLine(); ImGui::Checkbox(I18n::TrId("check_no_corrupted"), &f.noCorrupted); }

        const float full = ImGui::GetContentRegionAvail().x, box = em * 4.2f;
        if (!f.rows.empty() && ImGui::BeginTable("rows", 3, ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_RowBg, { full, 0.0f })) {
            ImGui::TableSetupColumn("mod", ImGuiTableColumnFlags_WidthFixed, full - 2 * box - ImGui::GetStyle().CellPadding.x * 6.0f);
            ImGui::TableSetupColumn("min", ImGuiTableColumnFlags_WidthFixed, box);
            ImGui::TableSetupColumn("max", ImGuiTableColumnFlags_WidthFixed, box);
            for (size_t i = 0; i < f.rows.size(); ++i) {
                Market::CheckRow& r = f.rows[i];
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::PushStyleColor(ImGuiCol_Text, r.on ? ImGui::GetStyleColorVec4(ImGuiCol_Text) : ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
                std::string text = r.text;
                if (r.kind == Market::CheckRow::Property || r.kind == Market::CheckRow::Total || r.kind == Market::CheckRow::Free) text += ": " + (r.unknown ? std::string("?") : BoxText(r.value));
                for (char& c : text) if (c == '\n') c = ' ';
                if (r.kind == Market::CheckRow::Implicit) text += std::string("  (") + I18n::Tr("check_implicit") + ")";
                if (r.kind == Market::CheckRow::Enchant) text += std::string("  (") + I18n::Tr("check_enchant") + ")";
                ImGui::BeginDisabled(!r.Searchable());
                if (ImGui::Checkbox((text + "###row" + std::to_string(i)).c_str(), &r.on)) f.missing = std::clamp(f.missing, 0, (std::max)(0, f.Mods() - 1));
                ImGui::PopStyleColor();
                ImGui::EndDisabled();
                if (!r.Searchable()) {
                    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s\n%s", text.c_str(), I18n::Tr("check_not_on_site"));
                } else if (ImGui::CalcTextSize(text.c_str()).x > full - 2 * box - em * 3.0f) NinjaPricerText::Tooltip(text.c_str());
                ImGui::TableNextColumn();
                if (r.valued) NumberBox('a', i, r.min, box);
                ImGui::TableNextColumn();
                if (r.valued) NumberBox('b', i, r.max, box);
            }
            ImGui::EndTable();
        }
        if (const int ticked = f.Mods(); ticked > 1) {
            f.missing = std::clamp(f.missing, 0, ticked - 1);
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(I18n::TrF("check_needed", { { "need", std::to_string(ticked - f.missing) }, { "all", std::to_string(ticked) } }).c_str());
            ImGui::SameLine(); if (ImGui::Button("-###fewer", { em * 1.6f, 0.0f }) && f.missing < ticked - 1) ++f.missing;
            ImGui::SameLine(); if (ImGui::Button("+###more", { em * 1.6f, 0.0f }) && f.missing > 0) --f.missing;
        }

        static constexpr std::pair<const char*, const char*> sellers[] = { { "securable", "check_instant" }, { "available", "check_available" }, { "online", "check_online" }, { "any", "check_any" } };
        const char* shown = "check_instant";
        for (const auto& [id, key] : sellers) if (m_CheckStatus == id) shown = key;
        ImGui::SetNextItemWidth(em * 11.0f);
        if (ImGui::BeginCombo("###check_status", I18n::Tr(shown))) {
            for (const auto& [id, key] : sellers) if (ImGui::Selectable(I18n::TrId(key), m_CheckStatus == id)) { m_CheckStatus = id; SaveSettings(); }
            ImGui::EndCombo();
        }
        const Market::CheckResult result = m_Market->Checked();
        const bool waiting = result.state == Market::CheckResult::Waiting;
        ImGui::SameLine();
        ImGui::BeginDisabled(waiting);
        if (ImGui::Button(I18n::TrId("check_search"), { em * 6.0f, 0.0f })) StartCheck();
        ImGui::EndDisabled();
        if (!result.address.empty()) {
            ImGui::SameLine();
            if (ImGui::Button(I18n::TrId("check_site"))) ShellExecuteA(nullptr, "open", result.address.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        }
        ImGui::Separator();
        const int64_t now = m_Market->Time();
        if (result.noFree) ImGui::TextWrapped("%s", I18n::Tr("check_no_free"));
        if (waiting) {
            const int64_t left = result.readyAt - now;
            ImGui::TextDisabled("%s", !st.problem.empty() ? st.problem.c_str() : left > 1 ? I18n::TrF("check_wait", { { "seconds", std::to_string(left) } }).c_str() : I18n::Tr("check_searching"));
        } else if (result.state == Market::CheckResult::Failed) {
            ImGui::TextWrapped("%s", result.status == 400 ? I18n::Tr("check_refused") : result.status ? I18n::TrF("check_error", { { "status", std::to_string(result.status) } }).c_str() : I18n::Tr("check_no_answer"));
        } else if (result.state == Market::CheckResult::Done && result.offers.empty()) {
            ImGui::TextWrapped("%s", I18n::Tr("check_nothing"));
        } else if (result.state == Market::CheckResult::Done) {
            if (result.worth) {
                const auto money = [&](float chaos) { return FormatPriceNumberLocal(ChaosToDisplay(chaos, m_CachedDivineInChaos, m_CachedExaltedInChaos)); };
                const PriceTag tag = MeasurePriceTag(ChaosToDisplay(result.worth->chaos, m_CachedDivineInChaos, m_CachedExaltedInChaos), em * 1.25f, {}, 0.0f, { "~", "" });
                const ImVec2 at = ImGui::GetCursorScreenPos();
                DrawPriceTag(ImGui::GetWindowDrawList(), em * 1.25f, at.x + 2.0f, at.y + 2.0f, tag, result.worth->chaos);
                ImGui::Dummy({ tag.totalW + em * 0.6f, tag.totalH + 4.0f });
                ImGui::SameLine();
                ImGui::TextDisabled("%s", I18n::TrF("check_range", { { "low", money(result.worth->low) }, { "high", money(result.worth->high) }, { "total", std::to_string(result.total) } }).c_str());
            }
            if (ImGui::BeginTable("offers", 4, ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_RowBg, { full, 0.0f })) {
                const float side = full - ImGui::GetStyle().CellPadding.x * 8.0f;
                ImGui::TableSetupColumn(I18n::Tr("check_price"), ImGuiTableColumnFlags_WidthFixed, side * 0.32f);
                ImGui::TableSetupColumn(I18n::Tr("check_level"), ImGuiTableColumnFlags_WidthFixed, side * 0.14f);
                ImGui::TableSetupColumn(I18n::Tr("check_listed"), ImGuiTableColumnFlags_WidthFixed, side * 0.18f);
                ImGui::TableSetupColumn(I18n::Tr("check_seller"), ImGuiTableColumnFlags_WidthFixed, side * 0.36f);
                ImGui::TableHeadersRow();
                for (const Market::Offer& o : result.offers) {
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn(); ImGui::TextUnformatted((BoxText(o.amount) + " " + o.currency).c_str());
                    ImGui::TableNextColumn(); if (o.itemLevel) ImGui::Text("%d", o.itemLevel);
                    ImGui::TableNextColumn(); if (o.listed) ImGui::TextUnformatted(AgoText(now - o.listed).c_str());
                    ImGui::TableNextColumn(); ImGui::TextUnformatted(o.account.c_str());
                }
                ImGui::EndTable();
            }
        } else if (!m_CheckAsked) ImGui::TextDisabled("%s", I18n::Tr("check_ready"));
    }

    // Its part of the Market tab.
    void DrawCheckSettings() {
        ImGui::SeparatorText(I18n::Tr("check_title"));
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(I18n::Tr("check_key"));
        ImGui::SameLine();
        DrawHotkeyButton("check", m_CheckKey, I18n::Tr("check_key_tip"));
        if (m_CheckKey != 0 && !Market::Keys::Allowed(m_CheckKey, m_CheckMods)) ImGui::TextWrapped("%s", I18n::Tr("check_key_letter"));
        else if (m_CheckKey != 0 && m_Keys.Refused()) ImGui::TextWrapped("%s", I18n::Tr("check_key_taken"));
        ImGui::Checkbox(I18n::TrId("check_at_once"), &m_CheckAtOnce);
        NinjaPricerText::Tooltip(I18n::Tr("check_at_once_tip"));
        ImGui::Separator();
    }

    Market::Keys m_Keys;
    int m_CheckKey = 'E';
    UINT m_CheckMods = MOD_CONTROL;
    bool m_CheckAtOnce = true;
    std::string m_CheckStatus = "securable";
    bool m_CheckOpen = false, m_CheckAsked = false;
    std::shared_ptr<const Market::Item> m_CheckItem;
    std::optional<Market::CheckForm> m_CheckForm;
    float m_CheckListPrice = 0.0f;
    ImVec2 m_CheckAt{};
    std::chrono::steady_clock::time_point m_CheckLookUntil{}, m_CheckMissedAt{};
    std::string m_CheckMissed;               // why there is no item
    std::string m_CheckBox, m_CheckTyped;    // the box typed into: "a3" = the lower bound of row 3
    bool m_CheckFresh = false;
    bool m_CheckLive = false;                // in the game on this frame
