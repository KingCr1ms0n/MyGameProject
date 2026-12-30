#pragma once

#include "Demo001/Source/UI/UiDataBinding.h"

namespace Aether::Demo001
{

// M8-04: death prompt and manor-start reset flow. The dead flag is derived from
// CharacterStatsComponent::Health <= 0; this panel owns no gameplay state.
class DeathOverlay
{
public:
    void Draw(UiDataBinding& binding) const;
};

} // namespace Aether::Demo001
