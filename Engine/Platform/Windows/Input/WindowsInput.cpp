#include "Platform/Windows/Input/WindowsInput.h"

namespace Aether::Input
{

void WindowsInput::OnKeyDown(uint32_t key, bool isRepeat)
{
    if (key >= kKeyCount)
    {
        return;
    }

    if (!isRepeat && !m_keysDown[key])
    {
        m_keysPressed[key] = true;
    }
    m_keysDown[key] = true;
}

void WindowsInput::OnKeyUp(uint32_t key)
{
    if (key >= kKeyCount)
    {
        return;
    }

    if (m_keysDown[key])
    {
        m_keysReleased[key] = true;
    }
    m_keysDown[key] = false;
}

void WindowsInput::OnMouseMove(int x, int y)
{
    if (!m_hasMouseMoved)
    {
        m_previousMouseX = x;
        m_previousMouseY = y;
        m_hasMouseMoved = true;
    }

    m_mouseX = x;
    m_mouseY = y;
    m_mouseDeltaX += x - m_previousMouseX;
    m_mouseDeltaY += y - m_previousMouseY;
    m_previousMouseX = x;
    m_previousMouseY = y;
}

void WindowsInput::OnMouseButtonDown(uint32_t button)
{
    if (button >= kMouseButtonCount)
    {
        return;
    }

    if (!m_buttonsDown[button])
    {
        m_buttonsPressed[button] = true;
    }
    m_buttonsDown[button] = true;
}

void WindowsInput::OnMouseButtonUp(uint32_t button)
{
    if (button >= kMouseButtonCount)
    {
        return;
    }

    if (m_buttonsDown[button])
    {
        m_buttonsReleased[button] = true;
    }
    m_buttonsDown[button] = false;
}

void WindowsInput::OnMouseWheel(int delta)
{
    m_mouseWheelDelta += delta;
}

void WindowsInput::BeginFrame()
{
    m_keysPressed.fill(false);
    m_keysReleased.fill(false);
    m_buttonsPressed.fill(false);
    m_buttonsReleased.fill(false);
    m_mouseDeltaX = 0;
    m_mouseDeltaY = 0;
    m_mouseWheelDelta = 0;
}

void WindowsInput::Reset()
{
    m_keysDown.fill(false);
    m_buttonsDown.fill(false);
    m_hasMouseMoved = false;
    BeginFrame();
}

bool WindowsInput::IsKeyDown(uint32_t key) const
{
    return key < kKeyCount && m_keysDown[key];
}

bool WindowsInput::WasKeyPressed(uint32_t key) const
{
    return key < kKeyCount && m_keysPressed[key];
}

bool WindowsInput::WasKeyReleased(uint32_t key) const
{
    return key < kKeyCount && m_keysReleased[key];
}

bool WindowsInput::IsMouseButtonDown(uint32_t button) const
{
    return button < kMouseButtonCount && m_buttonsDown[button];
}

bool WindowsInput::WasMouseButtonPressed(uint32_t button) const
{
    return button < kMouseButtonCount && m_buttonsPressed[button];
}

bool WindowsInput::WasMouseButtonReleased(uint32_t button) const
{
    return button < kMouseButtonCount && m_buttonsReleased[button];
}

} // namespace Aether::Input
