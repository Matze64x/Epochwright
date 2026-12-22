#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "app/game_setup.hpp"
#include "app/ui.hpp"
#include "sim/world.hpp"

namespace app
{
// Shortcuts to try things out: resources, epochs, and any unit or building, for every player.
class CheatWindow
{
public:
	struct Actions
	{
		std::vector<sim::Command> commands;
		bool reveals_map = false;
	};
	// what the next click on the map creates
	struct Creation
	{
		uint32_t type;
		sim::PlayerId owner;
	};

	CheatWindow(Ui& ui, const GameRules& rules);

	void toggle() { is_open = !is_open; }
	void stop_creating() { is_creating = false; }
	std::optional<Creation> get_creation() const;
	Actions draw(const sim::World& world, sim::PlayerId player, bool has_fog);

private:
	Ui& ui;
	bool is_open = false;
	bool is_creating = false;
	// by name, and their types
	std::vector<std::pair<std::string, uint32_t>> types;
	std::string filter;
	uint32_t chosen_type = 0;
	sim::PlayerId owner = 0;
};
} // namespace app
