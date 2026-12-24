#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <vector>

#include "app/civilizations.hpp"
#include "app/game_data.hpp"
#include "formats/scenario.hpp"
#include "sim/world.hpp"

namespace app
{
// The rules for the simulation, made from the game's tables. The type of an object is its position in the object table.
struct GameRules
{
	// Missions have some things that other games don't have.
	explicit GameRules(const GameData& data, bool is_for_missions = false);
	// made somewhere else, for each tech its entry; see load_second_game()
	GameRules(sim::Rules rules, std::vector<const formats::TechEntry*> techs, std::map<uint32_t, uint32_t> predecessors, std::vector<GameCivilization> civilizations);

	sim::Rules rules;
	// for each tech of the rules, its entry in the game's tech tree, which belongs to the data
	std::vector<const formats::TechEntry*> techs;
	// their entries for sim::Rules::powers
	std::vector<const formats::TechEntry*> powers;
	// by the number of the object
	std::map<uint32_t, uint32_t> types_by_object_id;
	// These fly, but on a map in space they are its ships and docks.
	std::vector<uint32_t> spaceships;
	std::vector<GameCivilization> civilizations;
	// by sim::Rules::crowns
	struct Crown
	{
		std::string name;
		std::string description;
		std::string icon;
	};
	std::vector<Crown> crowns;

	// For sorting techs in Rules::techs. What takes the place of another unit or building, by an upgrade or in a later epoch, has the same one.
	std::size_t get_place(uint32_t tech) const;
	// in Rules::techs; the script of a mission has to allow it
	bool is_only_for_missions(uint32_t tech) const { return mission_techs.contains(tech); }
	// the epoch that starts with the tech of this number, if any does
	std::optional<uint32_t> find_epoch(uint32_t tech_number) const;

private:
	// by type, what it takes the place of
	std::map<uint32_t, uint32_t> predecessors;
	std::set<uint32_t> mission_techs;
	// in Rules::research
	std::set<uint32_t> script_research;
	std::map<uint32_t, uint32_t> epochs_by_tech_number;

	void replace_old_versions(const GameData& data);
	void add_gates(const GameData& data, bool is_for_missions);
	void add_upgrades(const GameData& data, bool is_for_missions);
	bool is_useful(uint32_t tech) const;
	void remove_useless_buildings();
	void add_training_improvements();
	void set_powers(const GameData& data);
	// of the units and buildings that only the expansion has
	void set_skills(const GameData& data);
	void set_unit_powers(const GameData& data, bool is_for_missions);
};

struct StartingResources
{
	const char* name;
	sim::Resources resources;
};

// what the game offers in dbstartingresources, in ascending order
extern const std::array<StartingResources, 3> starting_resources;
// the same for Empire Earth II
extern const std::array<StartingResources, 3> second_starting_resources;

// the index in dbterrain, only in the expansion
constexpr uint8_t space_terrain = 79;
bool is_in_space(const formats::TerrainMap& map);

// The start of the game on a map. The entities are in the order of the scenario's objects. Without players, nobody fights.
sim::Setup make_setup(const formats::Scenario& scenario, const GameRules& rules, std::vector<sim::Setup::Player> players);
} // namespace app
