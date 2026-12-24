#pragma once

#include <functional>
#include <optional>
#include <vector>

#include "sim/world.hpp"

namespace app
{
// Who could go and get more of a resource: somebody without work, otherwise somebody who gets what most of the others do. The place
// is one that the player knows, close to where it is to be taken. None if there is nobody, or nowhere to get it.
// Those who are sent already don't count, and take up their places.
std::optional<sim::InteractCommand> assign_citizen(const sim::World& world, sim::PlayerId player, sim::Resource resource, const std::function<bool(const sim::Entity&)>& is_known, const std::vector<sim::InteractCommand>& sent);
} // namespace app
