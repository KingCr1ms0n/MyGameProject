#pragma once

#include "Demo001/Source/UI/UiDataBinding.h"

namespace Aether::Demo001
{

// Pause overlay visibility is read from GameTimeComponent::Paused via
// UiDataBinding::IsPaused(); the resume button only calls
// UiDataBinding::TogglePause(). This class holds no independent paused flag.
class PauseMenu
{
public:
    void Draw(UiDataBinding& binding);
};

} // namespace Aether::Demo001
