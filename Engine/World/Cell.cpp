#include "World/Cell.h"

#include <algorithm>

namespace Aether::World
{

bool Cell::AddEntity(Scene::EntityId id)
{
    if (!id.IsValid() || HasEntity(id))
    {
        return false;
    }
    Entities.push_back(id);
    return true;
}

bool Cell::RemoveEntity(Scene::EntityId id)
{
    const auto it = std::find(Entities.begin(), Entities.end(), id);
    if (it == Entities.end())
    {
        return false;
    }
    Entities.erase(it);
    return true;
}

bool Cell::HasEntity(Scene::EntityId id) const noexcept
{
    return std::find(Entities.begin(), Entities.end(), id) != Entities.end();
}

} // namespace Aether::World
