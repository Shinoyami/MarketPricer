// The controller's buttons, read only: nothing is pressed and nothing is kept from the game.
#pragma once

#include <Windows.h>
#include <Xinput.h>
#pragma comment(lib, "xinput9_1_0.lib")

#include <cstdint>
#include <string>
#include <utility>

namespace Market {

class Pad {
public:
    static constexpr uint32_t kLeftTrigger = 0x10000, kRightTrigger = 0x20000, kDefault = XINPUT_GAMEPAD_LEFT_THUMB | XINPUT_GAMEPAD_RIGHT_THUMB, kAll = 0x3F3FF;

    static std::string Name(uint32_t buttons) {
        static constexpr std::pair<uint32_t, const char*> names[] = { { XINPUT_GAMEPAD_BACK, "View" }, { XINPUT_GAMEPAD_START, "Menu" }, { XINPUT_GAMEPAD_LEFT_SHOULDER, "LB" }, { XINPUT_GAMEPAD_RIGHT_SHOULDER, "RB" },
            { kLeftTrigger, "LT" }, { kRightTrigger, "RT" }, { XINPUT_GAMEPAD_LEFT_THUMB, "L3" }, { XINPUT_GAMEPAD_RIGHT_THUMB, "R3" }, { XINPUT_GAMEPAD_DPAD_UP, "D-pad up" }, { XINPUT_GAMEPAD_DPAD_DOWN, "D-pad down" },
            { XINPUT_GAMEPAD_DPAD_LEFT, "D-pad left" }, { XINPUT_GAMEPAD_DPAD_RIGHT, "D-pad right" }, { XINPUT_GAMEPAD_A, "A" }, { XINPUT_GAMEPAD_B, "B" }, { XINPUT_GAMEPAD_X, "X" }, { XINPUT_GAMEPAD_Y, "Y" } };
        std::string out;
        for (const auto& [bit, name] : names) if (buttons & bit) out += (out.empty() ? "" : " + ") + std::string(name);
        return out;
    }

    // What is held on any controller now.
    uint32_t Read() {
        uint32_t down = 0;
        const ULONGLONG now = GetTickCount64();
        for (DWORD i = 0; i < 4; ++i) {
            if (now < m_retry[i]) continue;   // asking for one that is not there is slow
            XINPUT_STATE s{};
            if (XInputGetState(i, &s) != ERROR_SUCCESS) { m_retry[i] = now + 3000 + i * 250; continue; }
            down |= s.Gamepad.wButtons | (s.Gamepad.bLeftTrigger > 128 ? kLeftTrigger : 0) | (s.Gamepad.bRightTrigger > 128 ? kRightTrigger : 0);
        }
        return down & kAll;
    }

    // True once when all of `wanted` are down together, and again only after one was let go.
    bool Pressed(uint32_t down, uint32_t wanted) {
        const bool all = wanted && (down & wanted) == wanted;
        return all && !std::exchange(m_held, all) ? true : (m_held = all, false);
    }

    // Choosing the buttons: those held together, once all are let go. 0 = not yet.
    void Choose() { m_chosen = 0; m_armed = false; }
    uint32_t Chosen(uint32_t down) {
        if (!m_armed) { m_armed = !down; return 0; }   // what was held before does not count
        m_chosen |= down;
        return down ? 0 : m_chosen;
    }
    uint32_t Choosing() const { return m_chosen; }

private:
    ULONGLONG m_retry[4]{};
    bool m_held = false, m_armed = false;
    uint32_t m_chosen = 0;
};

}  // namespace Market
