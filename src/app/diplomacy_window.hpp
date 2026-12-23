#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "app/game_setup.hpp"
#include "app/ui.hpp"
#include "sim/world.hpp"

namespace app
{
// Who plays, who is whose ally, and giving resources to others.
class DiplomacyWindow
{
public:
	// all of them by player
	struct State
	{
		const sim::World& world;
		sim::PlayerId player;
		std::span<const std::string> names;
		// in GameData::colors
		std::span<const uint32_t> colors;
		// in GameRules::civilizations
		std::span<const std::optional<uint32_t>> civilizations;
		const GameRules& rules;
		// their scripts can want something from anyone, otherwise only allies get something
		bool is_mission;
		bool can_give;
	};

	explicit DiplomacyWindow(Ui& ui) : ui(ui) {}

	void toggle() { is_open = !is_open; }
	// returns whether it was open
	bool close() { return std::exchange(is_open, false); }
	// adds what the player gives to others
	void draw(const State& state, std::vector<sim::Command>& commands);

private:
	Ui& ui;
	bool is_open = false;
};
} // namespace app
