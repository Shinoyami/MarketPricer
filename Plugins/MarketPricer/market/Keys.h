// The price check's keys. Windows gives them to this plugin alone while they are taken: the game gets neither the
// shortcut nor the digits typed into a box. They are taken only while the overlay asks for them on every frame.
#pragma once

#include <Windows.h>

#include <atomic>
#include <mutex>
#include <thread>
#include <vector>

namespace Market {

class Keys {
public:
    static constexpr int kOpen = 1000;
    struct Wish { int key = 0; UINT mods = 0; bool escape = false, typing = false; bool operator==(const Wish&) const = default; };

    ~Keys() { Stop(); }
    void Start() {
        if (m_thread.joinable()) return;
        m_wish = {};
        m_pressed.clear();
        m_ready = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        m_thread = std::thread([this] { Loop(); });
        WaitForSingleObject(m_ready, 2000);
        CloseHandle(m_ready);
        m_ready = nullptr;
    }
    void Stop() {
        if (!m_thread.joinable()) return;
        PostMessageW(m_window, WM_QUIT, 0, 0);
        PostThreadMessageW(GetThreadId(m_thread.native_handle()), WM_QUIT, 0, 0);
        m_thread.join();
        m_window = nullptr;
    }
    // On every frame: what is to be taken now.
    void Want(const Wish& wish) {
        m_asked = GetTickCount64();
        {
            std::lock_guard lock(m_mutex);
            if (wish == m_wish) return;
            m_wish = wish;
        }
        PostMessageW(m_window, WM_APP, 0, 0);
    }
    std::vector<int> Take() { std::lock_guard lock(m_mutex); return std::exchange(m_pressed, {}); }
    bool Refused() const { return m_refused; }   // another program has the shortcut
    // A letter by itself would be missing in the chat.
    static bool Allowed(int key, UINT mods) { return key > 0 && key != VK_ESCAPE && ((mods & (MOD_CONTROL | MOD_ALT)) || (MapVirtualKeyW(static_cast<UINT>(key), MAPVK_VK_TO_CHAR) & 0xFFFF) == 0); }

private:
    static constexpr int kTyped[] = { '0', '1', '2', '3', '4', '5', '6', '7', '8', '9', VK_NUMPAD0, VK_NUMPAD1, VK_NUMPAD2, VK_NUMPAD3, VK_NUMPAD4, VK_NUMPAD5, VK_NUMPAD6, VK_NUMPAD7,
        VK_NUMPAD8, VK_NUMPAD9, VK_DECIMAL, VK_OEM_PERIOD, VK_OEM_COMMA, VK_OEM_MINUS, VK_SUBTRACT, VK_BACK, VK_DELETE, VK_RETURN, VK_TAB };

    void Loop() {
        m_window = CreateWindowExW(0, L"STATIC", L"MarketPricerKeys", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
        SetEvent(m_ready);
        SetTimer(m_window, 1, 500, nullptr);
        Wish now;            // what is taken
        const auto release = [&] {
            if (now.key) UnregisterHotKey(m_window, kOpen);
            if (now.escape) UnregisterHotKey(m_window, VK_ESCAPE);
            if (now.typing) for (const int k : kTyped) UnregisterHotKey(m_window, k);
            now = {};
        };
        for (MSG m; GetMessageW(&m, nullptr, 0, 0) > 0;) {
            if (m.message == WM_HOTKEY) {
                std::lock_guard lock(m_mutex);
                if (m_pressed.size() < 50) m_pressed.push_back(static_cast<int>(m.wParam));
            } else if (m.message == WM_APP || m.message == WM_TIMER) {
                Wish want;
                if (GetTickCount64() - m_asked < 1000) { std::lock_guard lock(m_mutex); want = m_wish; }   // no frames any more: nothing is taken
                if (want == now) continue;
                if (now.key && (now.key != want.key || now.mods != want.mods)) { UnregisterHotKey(m_window, kOpen); now.key = 0; }
                if (want.key && !now.key) {
                    if (RegisterHotKey(m_window, kOpen, want.mods | MOD_NOREPEAT, static_cast<UINT>(want.key))) { now.key = want.key; now.mods = want.mods; }
                    m_refused = !now.key;   // tried again on the next tick
                } else if (!want.key) m_refused = false;
                if (want.escape != now.escape) { if (want.escape) RegisterHotKey(m_window, VK_ESCAPE, 0, VK_ESCAPE); else UnregisterHotKey(m_window, VK_ESCAPE); now.escape = want.escape; }
                if (want.typing != now.typing) { for (const int k : kTyped) if (want.typing) RegisterHotKey(m_window, k, 0, static_cast<UINT>(k)); else UnregisterHotKey(m_window, k); now.typing = want.typing; }
                if (!want.key) now.mods = want.mods;
            } else DispatchMessageW(&m);
        }
        release();
        DestroyWindow(m_window);
    }
    HANDLE m_ready = nullptr;
    HWND m_window = nullptr;
    std::thread m_thread;
    std::atomic<ULONGLONG> m_asked{ 0 };
    std::atomic<bool> m_refused{ false };
    std::mutex m_mutex;
    Wish m_wish;
    std::vector<int> m_pressed;
};

}  // namespace Market
