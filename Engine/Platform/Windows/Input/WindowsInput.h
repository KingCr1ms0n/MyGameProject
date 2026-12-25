#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace Aether::Input
{

class WindowsInput
{
public:
    static constexpr std::size_t kKeyCount = 256;

    void OnKeyDown(uint32_t key, bool isRepeat);
    void OnKeyUp(uint32_t key);
    void OnMouseMove(int x, int y);
    void OnMouseButtonDown(uint32_t button);
    void OnMouseButtonUp(uint32_t button);
    void OnMouseWheel(int delta);

    void BeginFrame();
    void Reset();

    bool IsKeyDown(uint32_t key) const;
    bool WasKeyPressed(uint32_t key) const;
    bool WasKeyReleased(uint32_t key) const;

    bool IsMouseButtonDown(uint32_t button) const;
    bool WasMouseButtonPressed(uint32_t button) const;
    bool WasMouseButtonReleased(uint32_t button) const;

    int GetMouseX() const { return m_mouseX; }
    int GetMouseY() const { return m_mouseY; }
    int GetMouseDeltaX() const { return m_mouseDeltaX; }
    int GetMouseDeltaY() const { return m_mouseDeltaY; }
    int GetMouseWheelDelta() const { return m_mouseWheelDelta; }

private:
    static constexpr std::size_t kMouseButtonCount = 8;

    std::array<bool, kKeyCount> m_keysDown{};
    std::array<bool, kKeyCount> m_keysPressed{};
    std::array<bool, kKeyCount> m_keysReleased{};

    std::array<bool, kMouseButtonCount> m_buttonsDown{};
    std::array<bool, kMouseButtonCount> m_buttonsPressed{};
    std::array<bool, kMouseButtonCount> m_buttonsReleased{};

    int m_mouseX = 0;
    int m_mouseY = 0;
    int m_previousMouseX = 0;
    int m_previousMouseY = 0;
    int m_mouseDeltaX = 0;
    int m_mouseDeltaY = 0;
    int m_mouseWheelDelta = 0;
    bool m_hasMouseMoved = false;
};

} // namespace Aether::Input
