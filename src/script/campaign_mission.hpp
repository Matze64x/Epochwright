#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "formats/library_image.hpp"
#include "formats/second_map.hpp"
#include "script/program.hpp"
#include "sim/mission.hpp"
#include "sim/world.hpp"

namespace script
{
// A text of the game by its key, with what is put into it.
struct MissionText
{
	struct Argument
	{
		enum class Kind : uint8_t
		{
			Number,
			PlayerName,
			PlayerCivilization,
			// from 1, as the missions count them
			Resource,
			Text
		};
		std::string name;
		Kind kind = Kind::Number;
		double number = 0.0;
		// the key of another one
		std::string text{};
	};
	std::string key;
	std::vector<Argument> arguments{};
};

struct MissionObjective
{
	enum class Kind : uint8_t
	{
		Primary,
		Secondary,
		// if it fails, the mission is lost
		Lose
	};
	enum class State : uint8_t
	{
		Hidden,
		Open,
		Completed,
		Failed
	};
	// for the script
	std::string id;
	// keys of texts
	std::string name;
	std::string description;
	Kind kind = Kind::Primary;
	State state = State::Open;
	// by their names in the scenario
	std::vector<std::string> units{};
	std::vector<std::string> areas{};
	std::vector<std::string> territories{};
	std::vector<std::array<float, 2>> places{};
};

// What the mission is made of besides the map; all names are in lower case.
struct MissionData
{
	formats::LibraryImage library;
	std::shared_ptr<const formats::SecondMap> map;
	std::vector<MissionObjective> objectives;
	struct Version
	{
		uint32_t epoch;
		uint32_t type;
	};
	// in Rules::types, by the name of a unit or building, in the order of the epochs
	std::map<std::string, std::vector<Version>> types;
	// by the name of an attribute, whether each type has it
	std::map<std::string, std::vector<bool>> attributes;
	// in Rules::techs
	std::map<std::string, std::vector<uint32_t>> techs;
	// by the number that the map has for a unit
	std::map<uint32_t, sim::EntityId> units;
	// who plays here; the others in the map only have some things
	std::vector<sim::PlayerId> computers;
	sim::PlayerId human = 1;
	uint32_t seed = 1;
};

// something that only concerns whoever watches
struct MissionEvent
{
	enum class Kind : uint8_t
	{
		// a title and a text; the number is 1 if the game waits for it
		Dialog,
		// a text, which may be from the player with this number
		Message,
		ClearMessages,
		Subtitle,
		ClearSubtitle,
		// the name of one
		Objective,
		ShowObjective,
		// the names of files
		Voice,
		StopSounds,
		Music,
		Movie,
		Sound,
		// attention
		Alert,
		Cinematic,
		// numbers: a place
		LookAt,
		// in degrees, from the east
		Heading,
		// from 0 to 1
		Distance,
		// a place, and how long in seconds
		Flare,
		// a place and a radius
		Reveal,
		RevealTerritory,
		RevealArea,
		RevealAll,
		// whether there is any
		Fog,
		// of a unit with this number, the key of its new name
		UnitTitle,
		// a group of the player with the first number, the units follow
		ControlGroup,
		TimeOfDay,
		Month,
		Alliance
	};
	uint64_t tick = 0;
	Kind kind = Kind::Message;
	std::string name{};
	MissionText text{};
	std::array<double, 3> numbers{};
	std::vector<sim::EntityId> units{};
};

// A mission of a campaign of Empire Earth II: answers what its library asks for from the world, and does there what it wants.
class CampaignMission : public sim::Mission, private Host
{
public:
	explicit CampaignMission(std::shared_ptr<const MissionData> data);
	~CampaignMission() override;

	void tick(sim::MissionControl& new_control) override;
	void count_training(const sim::Entity& entity) override;
	void count_kill(sim::PlayerId player, const sim::Entity& victim) override;
	void count_conversion(sim::PlayerId player, const sim::Entity& entity) override;
	void count_trade(sim::PlayerId player, sim::PlayerId other) override;
	bool is_captured(sim::PlayerId player, sim::EntityId building, sim::PlayerId owner) const override;
	uint64_t get_hash() const override;

	const MissionData& get_data() const { return *data; }
	const std::vector<MissionEvent>& get_events() const { return events; }
	const std::vector<MissionObjective>& get_objectives() const { return objectives; }
	struct Timer
	{
		MissionText text;
		float seconds = 0.0f;
		bool is_running = false;
		bool is_shown = false;
	};
	const std::vector<Timer>& get_timers() const { return timers; }
	struct Status
	{
		MissionText text;
		bool is_shown = false;
	};
	const std::vector<Status>& get_statuses() const { return statuses; }
	struct Showing
	{
		std::string name;
		uint64_t first_tick = 0;
		uint64_t end_tick = 0;
	};
	// the last one that was started, if it isn't over yet
	std::optional<Showing> get_cinematic(uint64_t tick) const;
	std::optional<sim::EntityId> find_unit(std::string_view name) const;
	const formats::SecondMap::Area* find_area(std::string_view name) const;
	std::optional<sim::Vec2> find_territory_center(std::string_view name) const;
	// what it asked for that isn't there, each once
	const std::set<std::string, std::less<>>& get_unsupported() const { return unsupported; }
	// why it stopped, if it did
	const std::string& get_error() const { return error; }

private:
	friend struct MissionFunctions;

	std::shared_ptr<const MissionData> data;
	Program program;
	// only during a tick
	sim::MissionControl* control = nullptr;
	bool has_started = false;
	std::string error;
	uint64_t now = 0;
	uint32_t random_state;
	std::map<std::string, sim::EntityId, std::less<>> units;
	std::map<std::string, std::vector<sim::EntityId>, std::less<>> groups;
	std::map<std::string, uint32_t, std::less<>> territories;
	std::vector<std::optional<sim::Vec2>> territory_centers;
	std::vector<sim::EntityId> selection;
	sim::Formation formation;
	std::vector<MissionObjective> objectives;
	std::vector<Timer> timers;
	std::vector<Status> statuses;
	std::vector<MissionEvent> events;
	MissionText format;
	std::optional<Showing> cinematic;
	float placement_angle = 0.0f;
	std::optional<std::pair<sim::PlayerId, sim::PlayerId>> proposal;
	std::set<std::pair<sim::PlayerId, sim::PlayerId>> locked_diplomacy;
	// who gave up
	std::set<sim::PlayerId> surrendered;
	// by player and type
	std::map<std::pair<sim::PlayerId, uint32_t>, uint32_t> trained;
	// by player, victim and type
	std::map<std::tuple<sim::PlayerId, sim::PlayerId, uint32_t>, uint32_t> killed;
	std::map<std::tuple<sim::PlayerId, sim::PlayerId, uint32_t>, uint32_t> converted;
	// when two players last traded with each other
	std::map<std::pair<sim::PlayerId, sim::PlayerId>, uint64_t> trades;
	// those that were killed not long ago
	struct Body
	{
		uint64_t tick;
		sim::PlayerId player;
		uint32_t type;
		sim::Vec2 position;
	};
	std::vector<Body> bodies;
	// how many of them are in a group as well
	std::map<std::string, uint32_t, std::less<>> dead_counts;
	// what can't be hurt because of an effect, whose number is one more than its position
	std::vector<std::vector<sim::EntityId>> effects;
	std::set<sim::EntityId> uncapturable;
	struct Factors
	{
		uint32_t damage = 100;
		uint32_t time = 100;
		uint32_t costs = 100;
	};
	std::map<sim::PlayerId, Factors> factors;
	std::set<std::string, std::less<>> unsupported;
	uint32_t sound_count = 0;

	double call(const FunctionInfo& function, Arguments& arguments) override;
	bool has_cinematic_reached(float seconds) const override;
	bool is_cinematic_finished() const override;

	const sim::World& get_world() const { return control->get_world(); }
	void start();
	void add_event(MissionEvent event);
	bool is_there(sim::EntityId id) const;
	std::vector<sim::EntityId> get_group(std::string_view name) const;
	// what is left of the selection, which is empty from then on
	std::vector<sim::EntityId> take_selection();
	std::optional<uint32_t> find_type(std::string_view name, sim::PlayerId player) const;
	std::optional<sim::Vec2> find_area_center(std::string_view name) const;
	static bool is_in(const formats::SecondMap::Area& area, sim::Vec2 position);
	bool is_in_territory(std::string_view name, sim::Vec2 position) const;
	bool fits_mode(sim::PlayerId owner, sim::PlayerId player, int32_t mode) const;
	// by type; none if nothing has this name
	std::vector<bool> find_types(std::string_view name, bool is_attribute);
	sim::Vec2 get_position(sim::EntityId id) const;
	std::optional<sim::EntityId> create(sim::PlayerId player, std::string_view type, bool is_special, sim::Vec2 position, float angle, std::optional<sim::EntityId> carrier = std::nullopt);
	void set_state(std::string_view objective, MissionObjective::State state);
	MissionObjective* find_objective(std::string_view name);
	bool sees_any(std::span<const sim::EntityId> watchers, std::span<const sim::EntityId> targets) const;
	void make_alliance(sim::PlayerId a, sim::PlayerId b);
	uint32_t get_random(uint32_t count);
};

std::string to_lower(std::string_view text);
} // namespace script
