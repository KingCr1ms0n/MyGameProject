#include "Gameplay/Character/CharacterInputMapper.h"

#include <cmath>
#include <string_view>

namespace Aether::Gameplay
{

namespace
{

bool IsActionDown(
    const Input::WindowsInput& input,
    const Game::InputActionMap& actions,
    std::string_view action) noexcept
{
    const uint32_t code = actions.KeyCode(action);
    if (code == 0) return false;
    if (code >= Game::InputActionMap::kMouseBase)
    {
        return input.IsMouseButtonDown(code - Game::InputActionMap::kMouseBase);
    }
    return input.IsKeyDown(code);
}

bool WasActionPressed(
    const Input::WindowsInput& input,
    const Game::InputActionMap& actions,
    std::string_view action) noexcept
{
    const uint32_t code = actions.KeyCode(action);
    if (code == 0 || code >= Game::InputActionMap::kMouseBase) return false;
    return input.WasKeyPressed(code);
}

} // namespace

CharacterInput BuildCharacterInput(
    const Input::WindowsInput& input,
    const Game::InputActionMap& actions,
    float yaw,
    float lookSpeed) noexcept
{
    CharacterInput result;
    const float forward = (IsActionDown(input, actions, "MoveForward") ? 1.0f : 0.0f) -
                          (IsActionDown(input, actions, "MoveBackward") ? 1.0f : 0.0f);
    const float right = (IsActionDown(input, actions, "MoveRight") ? 1.0f : 0.0f) -
                        (IsActionDown(input, actions, "MoveLeft") ? 1.0f : 0.0f);
    const Math::Vector3 cameraForward{ std::sin(yaw), 0.0f, std::cos(yaw) };
    const Math::Vector3 cameraRight{ std::cos(yaw), 0.0f, -std::sin(yaw) };
    result.MoveDirection = cameraForward * forward + cameraRight * right;
    result.Sprint = IsActionDown(input, actions, "Sprint");
    result.JumpPressed = WasActionPressed(input, actions, "Jump");
    result.WheelDelta = static_cast<float>(input.GetMouseWheelDelta());

    if (input.IsMouseButtonDown(1) || input.IsMouseButtonDown(0))
    {
        result.LookDeltaYaw = static_cast<float>(input.GetMouseDeltaX()) * lookSpeed;
        result.LookDeltaPitch = -static_cast<float>(input.GetMouseDeltaY()) * lookSpeed;
    }
    return result;
}

bool WasToggleCharacterModePressed(
    const Input::WindowsInput& input,
    const Game::InputActionMap& actions) noexcept
{
    return WasActionPressed(input, actions, "ToggleCharacterMode");
}

} // namespace Aether::Gameplay
