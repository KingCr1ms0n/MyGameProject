#pragma once

#include "Demo001/Source/UI/UiDataBinding.h"

namespace Aether::Demo001
{

// Draws the always-on HUD (health / stamina / hunger / thirst / game time /
// character status), the bottom-center interaction prompt and UI toast.
// All gameplay values come from UiDataBinding::ReadHud() /
// ReadInteractionPrompt(), which read ECS components live every frame.
class HudPanel
{
public:
    void Draw(const UiDataBinding& binding) const;
};

} // namespace Aether::Demo001
