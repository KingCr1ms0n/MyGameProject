#pragma once

#include "Demo001/Source/UI/UiDataBinding.h"

namespace Aether::Demo001
{

// 20-slot inventory view. Enumerates UiDataBinding::ReadSlots() (a direct mirror
// of InventoryComponent::Slots) every frame; "Drop" calls
// InventorySystem::DropItem via UiDataBinding::DropSlot.
// The selected-slot index is UI-only presentation state.
class InventoryPanel
{
public:
    void Draw(UiDataBinding& binding);

private:
    int m_selectedSlot = -1;
};

} // namespace Aether::Demo001
