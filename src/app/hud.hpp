#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include <glm/glm.hpp>

#include "app/fog_of_war.hpp"
#include "app/game_setup.hpp"
#include "app/ui.hpp"
#include "formats/scenario.hpp"
#include "sim/world.hpp"

namespace app
{
// by sim::Resource
constexpr std::array<const char*, sim::resource_count> resource_names{"food", "wood", "stone", "gold", "iron", "tin", "saltpeter", "oil", "uranium"};
// what the player lacks, to tell them
std::string describe_missing(const sim::Resources& available, const sim::Resources& costs);

// an order whose target is to be chosen
enum class TargetOrder : uint8_t
{
	Move,
	AttackMove,
	Patrol,
	Guard
};

// The interface on top of the map: resources, the map as a whole, what is selected, and the buttons for what it can do.

class Hud
{
public:
	struct State
	{
		const sim::World& world;
		const FogOfWar& fog;
		sim::PlayerId player;
		std::span<const sim::EntityId> selection;
		// the part of the ground that is on the screen, as its corners in cells
		std::array<glm::vec2, 4> visible_ground;
		int speed;
		bool is_paused;
		// by player, in GameRules::civilizations
		std::span<const std::optional<uint32_t>> civilizations;
		// by player, in GameData::colors
		std::span<const uint32_t> colors;
		// of those that have one of their own
		const std::map<sim::EntityId, std::string>* names = nullptr;
		// places that are to be noticed on the small map, in cells
		std::span<const glm::vec2> marks{};
		// where the player is under attack, in cells
		std::span<const glm::vec2> attacks{};
		float seconds = 0.0f;
		// of the keys from 0
		std::span<const std::vector<sim::EntityId>> groups{};
		sim::Formation formation{};
		// the one whose target is being chosen
		std::optional<TargetOrder> target_order{};
		// the menu or something else gets the keys
		bool ignores_keys = false;
	};
	// what the player did with it
	struct Actions
	{
		std::vector<sim::Command> commands;
		// a building whose place is to be chosen, in Rules::techs
		std::optional<uint32_t> building_tech;
		std::optional<TargetOrder> target_order;
		// how groups are to move from now on
		std::optional<sim::Formation> formation;
		// whose button was clicked
		std::optional<std::size_t> group;
		// the target of an ability is to be chosen
		bool wants_ability_target = false;
		// that of a power, in sim::Rules::powers
		std::optional<uint32_t> wanted_power;
		// clicks on the small map, in cells
		std::optional<glm::vec2> camera_target;
		std::optional<glm::vec2> order_target;
		std::vector<sim::EntityId> selected_entities;
		bool wants_idle_worker = false;
		// of which somebody else is to get more, and how many of them
		std::optional<std::pair<sim::Resource, uint32_t>> wanted_resource;
		// opens or closes the window with the players
		bool wants_diplomacy = false;
		// why a click did nothing
		std::optional<std::string> message;
	};

	// the colors of the ground are by terrain index, if they aren't those of the first game
	Hud(Ui& ui, const GameRules& rules, const formats::TerrainMap& map, std::span<const glm::vec3> ground_colors, render::Renderer& renderer);

	Actions draw(const State& state);
	// where the interface at the bottom of the window begins
	float get_top() const { return top; }
	// In the building menu, whether a group was chosen, so that the next key is for a building.
	bool has_open_group() const { return open_group.has_value(); }
	void close_group() { open_group.reset(); }

private:
	Ui& ui;
	const GameRules& rules;
	glm::vec2 map_extent;
	uint32_t map_size;
	// see formats::TerrainMap
	bool is_map_upright;
	UiImage map_image;
	float top = 0.0f;
	// BuildingGroup, and for whom
	std::optional<uint32_t> open_group;
	sim::EntityId group_builder = 0;

	void draw_resources(const State& state, Actions& actions);
	// those that the player has made with Ctrl and a number
	void draw_groups(const State& state, Actions& actions);
	void draw_wonders(const State& state);
	void draw_civilizations(const State& state) const;
	// what the first selected unit or building can improve about itself, at the lower end of the area
	void draw_improvements(const State& state, ImVec2 position, ImVec2 size, Actions& actions);
	// What they can be sent to do; returns where the next button goes.
	float draw_orders(const State& state, ImVec2 position, Actions& actions);
	// how the selected soldiers behave
	float draw_stances(const State& state, ImVec2 position, Actions& actions);
	// how groups go and stand
	void draw_formations(const State& state, float right, float y, Actions& actions);
	// buys and sells at a market
	void draw_market(const State& state, float right, float y, Actions& actions);
	void draw_ability(const State& state, ImVec2 position, Actions& actions);
	void draw_powers(const State& state, ImVec2 position, Actions& actions);
	static bool has_stance(const State& state, sim::EntityId id);
	bool draw_text_button(const char* label, ImVec2 position, const char* description);
	void draw_map(const State& state, ImVec2 position, ImVec2 size, Actions& actions);
	void draw_territories(ImDrawList* list, const State& state, ImVec2 position, ImVec2 size) const;
	// returns the one at the mouse
	std::optional<sim::Resource> draw_resources(ImDrawList* list, const State& state, ImVec2 position, ImVec2 size) const;
	void draw_fog(ImDrawList* list, const State& state, ImVec2 position, ImVec2 size) const;
	void draw_selection(const State& state, ImVec2 position, ImVec2 size, Actions& actions);
	// behavior and orders in the first row, and improvements in the last one
	void draw_commands(const State& state, ImVec2 position, ImVec2 size, Actions& actions);
	// Above the panel: what can be trained, built or researched, with the upgrade of each unit above it.
	void draw_production(const State& state, Actions& actions);
	// pressed with the key as well, if it has one
	void draw_tech_button(const State& state, uint32_t tech, ImVec2 corner, float size, Actions& actions, std::optional<KeyAction> key = std::nullopt, bool is_dimmed = false);
	void draw_upgrade_arrow(ImVec2 corner, float size) const;
	// a small one in the corner
	void draw_key(KeyAction action, ImVec2 corner, float size) const;
	// red where the player doesn't have enough
	void draw_costs(const State& state, const sim::Resources& costs) const;
	// improves what is selected itself
	bool is_own_upgrade(const State& state, uint32_t tech) const;
	// some change with the epoch of their player
	std::optional<UiImage> find_icon(uint32_t tech, uint32_t epoch);
	std::optional<UiImage> find_type_icon(uint32_t type, uint32_t epoch);
	// ButtonEntry::id of what it has in the epoch instead of its usual one
	std::optional<uint32_t> find_new_button(uint32_t type, uint32_t epoch) const;
	std::string find_named_icon(uint32_t type) const;
	// the path of its picture; empty if it has none
	std::string find_type_picture(uint32_t type, uint32_t epoch) const;
	std::string find_picture(std::optional<uint32_t> type, uint32_t epoch, std::optional<uint32_t> usual_button) const;
	bool is_upgrade(uint32_t tech) const { return !rules.rules.techs[tech].type && !rules.rules.techs[tech].upgrades.empty(); }
	void draw_stats(const State& state, const sim::Entity& entity, ImVec2 position, float width, bool is_short);
	// some units drive instead of walking
	UiImage get_stat_picture(std::size_t stat, const sim::EntityType& type);
	void draw_stat_icon(ImDrawList* list, std::size_t stat, const sim::EntityType& type, ImVec2 position, float size);
	// costs, time and what it is good for
	// whether something that can only be done once is in the queue of one of the player's buildings
	bool is_in_progress(const State& state, uint32_t tech_index) const;
	void draw_tech_tooltip(const State& state, uint32_t tech) const;
	std::string describe_tech(const State& state, uint32_t tech) const;
	bool draw_icon_button(const char* id, const std::optional<UiImage>& image, const std::string& name, float size, bool is_enabled);
	std::string get_tech_name(uint32_t tech) const;
	std::string get_type_name(uint32_t type) const;
	// such as " (Tab)"; empty without a key
	std::string describe_key(KeyAction action) const;
	std::string get_research_text(uint32_t tech) const;
	// from 0 to 1, with the second coordinate up
	glm::vec2 to_map(glm::vec2 cell) const;
	glm::vec2 from_map(glm::vec2 position) const;
};
} // namespace app
