#pragma once

#include <span>

#include "formats/object_table.hpp"
#include "formats/scenario.hpp"
#include "sim/world.hpp"

namespace app
{
// The start of the game on a scenario's map. The entities are in the order of the scenario's objects.
sim::Setup make_setup(const formats::Scenario& scenario, std::span<const formats::ObjectEntry> object_table);
} // namespace app
