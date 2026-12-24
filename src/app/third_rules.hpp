#pragma once

#include <array>
#include <memory>

#include "app/second_rules.hpp"

namespace app
{
// Empire Earth III in the same form. Its three civilizations have units, buildings and research of their own, in five epochs. What it does in
// other ways is replaced by what the other games have: its raw material is our wood and its wealth is our gold, which workers get from
// trees and deposits, instead of warehouses with a fixed number of them. Everything is there from its epoch on, without being unlocked.
// Throws if the tables lack something that every game needs.
std::unique_ptr<const SecondGame> load_third_game(std::shared_ptr<const SecondGameModels> tables);

// what a town starts with, by the region of its civilization
struct ThirdTown
{
	const char* center;
	const char* worker;
};
constexpr std::array<ThirdTown, 3> third_towns{{{"WST_city_center1", "WST_worker_forest1"}, {"MID_city_center1_u", "MID_worker_forest1"}, {"EST_city_center1", "EST_worker_forest1"}}};
} // namespace app
