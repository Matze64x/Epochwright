#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include <glm/vec3.hpp>
#include <imgui.h>

#include "app/game_setup.hpp"
#include "app/ui.hpp"
#include "sim/world.hpp"

namespace app
{
// What everybody did in a game that is over: a table, and how it went over time.
class StatisticsWindow
{
public:
	// all of them by player
	struct State
	{
		const sim::World& world;
		std::span<const std::string> names;
		// in GameData::colors
		std::span<const uint32_t> colors;
		// in GameRules::civilizations
		std::span<const std::optional<uint32_t>> civilizations;
		const GameRules& rules;
		// they have more players than take part
		bool is_mission;
	};

	explicit StatisticsWindow(Ui& ui) : ui(ui) {}

	void open() { is_shown = true; }
	bool is_open() const { return is_shown; }
	// returns whether it was open
	bool close() { return std::exchange(is_shown, false); }
	void draw(const State& state);

private:
	enum class Graph : uint32_t
	{
		Army,
		Citizens,
		Resources,
		Epochs
	};

	struct Row
	{
		sim::PlayerId player;
		std::string name;
		ImU32 color;
	};

	Ui& ui;
	bool is_shown = false;
	Graph graph = Graph::Army;

	std::vector<Row> find_rows(const State& state) const;
	void draw_table(const State& state, std::span<const Row> rows);
	void draw_graph_buttons();
	void draw_lines(const State& state, std::span<const Row> rows, ImVec2 size);
	void draw_epochs(const State& state, std::span<const Row> rows, ImVec2 size);
};
} // namespace app
