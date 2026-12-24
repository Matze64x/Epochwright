#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <optional>
#include <string>
#include <vector>

namespace formats
{
// Maps and scenarios of the second game (see docs/formats/lchunk.md). Positions are in cells, the first coordinate goes to the
// right and the second one up on the game's map. Everything that is on a map is within it.
struct SecondMap
{
	// a piece of a cliff, which fills a cell
	struct Cliff
	{
		uint32_t x;
		uint32_t y;
		// how it goes on at the bottom, right, top and left side of the cell: 1 for up, -1 for down, 0 for no cliff
		std::array<int8_t, 4> sides;
	};
	// everything but trees
	struct Unit
	{
		uint32_t id;
		// what the tables call it
		std::string type;
		std::array<float, 2> position;
		// in radians
		float angle;
		// 0 is nature
		uint32_t player;
		// of pieces of roads and bridges
		struct Connection
		{
			// along the angle
			float length;
			// the ids of others that it touches
			std::vector<uint32_t> neighbors;
		};
		std::optional<Connection> connection{};
	};
	struct Tree
	{
		// among the tree names
		uint32_t type;
		std::array<float, 2> position;
	};
	struct StartPosition
	{
		uint32_t player;
		std::array<float, 2> position;
	};

	// in cells
	uint32_t width = 0;
	uint32_t height = 0;
	// These are per corner, of which there is one more than cells in each direction, row by row. The water is at 0.
	std::vector<float> heights;
	// among the terrain names
	std::vector<uint16_t> terrain_indices;
	std::vector<std::string> terrain_names;
	// "Temperate", "Arid" or "Tropical", from whose tables the terrain is
	std::string climate;
	std::vector<Cliff> cliffs;
	// per cell, the number of the territory, or -1 where nobody can build
	std::vector<int32_t> territories;
	uint32_t territory_count = 0;
	std::vector<Unit> units;
	std::vector<std::string> tree_names;
	std::vector<Tree> trees;
	std::vector<StartPosition> start_positions;
	// What only maps of the third game have: places where something can be built.
	struct Site
	{
		enum class Kind : uint8_t
		{
			// for the center of another town
			Village,
			Mine,
			Quarry,
			Forest,
			Fish
		};
		Kind kind;
		std::array<float, 2> position;
	};
	std::vector<Site> sites;

	// what only the scenarios of campaigns have, see read_second_scenario()
	struct Player
	{
		uint32_t id;
		// among the game's civilizations, or -1
		int32_t civilization;
		// the keys of texts, or none
		std::string leader;
		std::string name;
		uint32_t color;
		// from 1
		uint32_t epoch;
		bool is_computer;
	};
	struct Area
	{
		std::string name;
		std::array<float, 2> center;
		// half of both sides; both are the radius of a circle
		std::array<float, 2> size;
		// in radians
		float angle;
		bool is_circle;
	};
	// a unit, a territory or something else with a name, or what it is called
	struct Name
	{
		std::string name;
		uint32_t id;
	};
	struct Group
	{
		std::string name;
		std::vector<uint32_t> units;
	};
	// the way of the camera
	struct Shot
	{
		struct Point
		{
			std::array<float, 3> position;
			// from 0 to 1, how much of the way is over there
			float progress;
		};
		enum class TargetKind : uint8_t
		{
			// in this direction
			Direction = 1,
			Point,
			Unit,
			Area
		};
		// what it looks at from this progress on
		struct Target
		{
			float progress;
			TargetKind kind;
			// from the unit or the middle of the area, if it is one of these
			std::array<float, 3> position;
			std::string name;
		};
		// when it has got how far
		struct Time
		{
			float progress;
			float seconds;
		};

		std::string name;
		// whose position is added to those of the points; none if they are on the map
		std::string followed_unit;
		std::array<float, 3> offset;
		std::vector<Point> points;
		std::vector<Target> targets;
		std::vector<Time> times;
	};
	struct Cinematic
	{
		std::string name;
		std::vector<std::string> shots;
	};
	enum class Diplomacy : uint8_t
	{
		Hostile,
		Neutral,
		Allied
	};
	static constexpr std::size_t player_limit = 16;
	std::vector<Player> players;
	std::vector<Area> areas;
	std::vector<Name> unit_names;
	// the keys of the texts that units are called by
	std::vector<Name> unit_titles;
	std::vector<Name> territory_names;
	std::vector<Group> groups;
	std::vector<Shot> shots;
	std::vector<Cinematic> cinematics;
	// what each player is to each other one; a row for each player
	std::vector<std::array<Diplomacy, player_limit>> diplomacy;
	// the path of the library with its script, or none
	std::string script;

	std::size_t get_corner(uint32_t x, uint32_t y) const { return std::size_t(y) * (width + 1) + x; }
};

SecondMap read_second_map(std::span<const std::byte> data);
// those of the third game are in two files; the other one has the ground, of which only the corners of cells are used
SecondMap read_third_map(std::span<const std::byte> data, std::span<const std::byte> ground);
// of either game; throws a std::runtime_error if it can't be read, a FormatError if it isn't valid
SecondMap read_second_map_file(const std::filesystem::path& path);
// the same with what the mission needs; those of the expansion are different
SecondMap read_second_scenario(std::span<const std::byte> data);
} // namespace formats
