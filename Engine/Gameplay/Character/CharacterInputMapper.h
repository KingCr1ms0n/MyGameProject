#pragma once

#include <cstdint>

#include "Game/GameConfig.h"
#include "Gameplay/Character/CharacterTypes.h"
#include "Platform/Windows/Input/WindowsInput.h"

namespace Aether::Gameplay
{

// Translates Win32 key state through InputActionMap into a controller-friendly
// CharacterInput. WASD are interpreted relative to the current camera yaw so
// that "forward" always follows the view direction.
CharacterInput BuildCharacterInput(
    const Input::WindowsInput& input,
    const Game::InputActionMap& actions,
    float yaw,
    float lookSpeed = 0.003f) noexcept;

bool WasToggleCharacterModePressed(
    const Input::WindowsInput& input,
    const Game::InputActionMap& actions) noexcept;

} // namespace Aether::Gameplay
