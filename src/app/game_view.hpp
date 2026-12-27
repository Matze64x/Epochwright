#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include <SDL3/SDL_video.h>
#include <glm/glm.hpp>

#include "app/chat_box.hpp"
#include "app/animator.hpp"
#include "app/battle_effects.hpp"
#include "app/fog_of_war.hpp"
#include "app/game_sounds.hpp"
#include "app/cheat_window.hpp"
#include "app/hud.hpp"
#include "app/map_assets.hpp"
#include "app/match.hpp"
#include "app/mission_screen.hpp"
#include "app/mission_view.hpp"
#include "app/second_mission_view.hpp"
#include "app/diplomacy_window.hpp"
#include "app/statistics_window.hpp"
#include "app/music_box.hpp"
#include "app/net_game.hpp"
#include "app/options_window.hpp"
#include "app/rts_camera.hpp"
#include "app/saved_games.hpp"
#include "app/second_terrain.hpp"
#include "app/sound_player.hpp"
#include "app/ui.hpp"
#include "app/viewer.hpp"
#include "net/pacer.hpp"
#include "sim/replay.hpp"

namespace app
{
// Runs a match, shows it and turns the player's input into commands.
class GameView : public Viewer
{
public:
	struct Start
	{
		// in cells; none shows the whole map, or the town of the player
		std::optional<float> distance;
		// a cell; none is the middle of the map
		std::optional<glm::vec2> target;
		// its commands are given again, instead of those of the computer players
		std::optional<sim::Replay> replay;
		// a saved game, which is played again up to its end before it goes on
		std::optional<sim::Replay> saved_game;
		// where the player can save games
		std::filesystem::path save_directory;
		// where the game is written to at the end
		std::optional<std::string> record_path;
		int speed = 1;
		// whether the human only sees what is close to their own
		bool has_fog = true;
		// of a mission
		std::optional<CampaignFiles> campaign_files;
		// The game with other people that this is a part of, which has to outlive the view. Its state comes from there.
		NetGame* net = nullptr;
	};

	// What goes on in a view with other graphics after the old ones were lost. Everything else is found anew.
	struct Kept
	{
		std::unique_ptr<sim::Recorder> game;
		FogOfWar fog;
		RtsCamera camera;
		std::vector<sim::EntityId> selection;
		std::array<std::vector<sim::EntityId>, group_count> groups;
		std::map<sim::EntityId, glm::vec2> formation_directions;
		std::vector<sim::Command> pending_commands;
		std::size_t next_replay_tick;
		std::vector<std::string> player_names;
		std::vector<sim::PlayerId> crown_holders;
		int speed;
		bool is_paused;
		bool is_net_game;
		net::Pacer pacer;
		float tick_seconds;
		bool is_result_hidden;
		bool is_end_known;
	};
	struct Interrupted
	{
		// without the files of a campaign
		Start start;
		// Of the kept game. A mission is played again up to here instead, as a saved game, since its view has a state of its own.
		std::optional<Match> match;
		std::unique_ptr<Kept> kept;
	};

	GameView(render::Renderer& renderer, Ui& ui, OptionsWindow& options, SoundPlayer& sound_player, MusicBox& music_box, const GameRules& rules, Match new_match, Start new_start, std::unique_ptr<Kept> kept = nullptr);
	~GameView() override;

	void handle_input(const vkte::EventHandler& event_handler, float seconds) override;
	render::View get_view(vk::Extent2D resolution) const override;
	void keep_going(float seconds) override;
	void go_on_unseen(float seconds) override;
	void draw_debug_ui() override;
	void draw_overlay() override;
	bool is_done() const override { return is_closing; }
	// something that didn't work, for a while
	void tell(std::string text) { show_message(std::move(text)); }
	// What comes after a mission: whether it is the next one, or the same again. Once.
	enum class Continuation : uint8_t
	{
		SameMission,
		NextMission
	};
	std::optional<Continuation> take_continuation() { return std::exchange(continuation, std::nullopt); }
	// whether the player has won what the match is about, once
	bool take_victory() { return std::exchange(has_new_victory, false); }
	const std::string& get_match_name() const { return match.name; }
	// for a player who leaves; not after the end, nor games with others
	bool is_worth_saving() const;
	uint64_t get_tick_count() const { return game->get_world().get_tick_count(); }
	sim::Replay get_replay() const { return game->get_replay(); }
	// everything that goes on in another view; this one can only be destroyed afterwards
	Interrupted interrupt();
	// the player wants to continue this one instead, once
	std::optional<std::filesystem::path> take_saved_game() { return std::exchange(chosen_game, std::nullopt); }

private:
	// what a right click does with the selected ones
	struct FoundOrder
	{
		Pointer pointer = Pointer::Normal;
		std::optional<sim::EntityId> target;
		// why it isn't possible
		std::string problem;
	};

	render::Renderer& renderer;
	Ui& ui;
	const KeyBindings& keys;
	const GameRules& rules;
	Match match;
	Start start;
	formats::TerrainMap terrain;
	// only in the second game
	std::optional<SecondTerrain> second_terrain;
	RtsCamera camera;
	// none after interrupt()
	std::unique_ptr<sim::Recorder> game;
	ModelLibrary models;
	BattleEffects effects;
	Hud hud;
	CheatWindow cheats;
	DiplomacyWindow diplomacy;
	StatisticsWindow statistics;
	std::vector<std::string> player_names;
	// who had the crowns when we last looked
	std::vector<sim::PlayerId> crown_holders;
	FogOfWar fog;
	SoundPlayer& sound_player;
	MusicBox& music_box;
	GameSounds sounds;
	std::unique_ptr<MissionScreen> mission;
	bool is_skipping = false;
	std::vector<sim::EntityId> told_selection;
	std::optional<Continuation> continuation;
	bool has_new_victory = false;
	std::size_t next_replay_tick = 0;
	// given in the next tick
	std::vector<sim::Command> pending_commands;
	std::vector<sim::EntityId> selection;
	std::array<std::vector<sim::EntityId>, group_count> groups;
	// where the left button went down, in window coordinates
	std::optional<glm::vec2> selection_start;
	glm::vec2 mouse_position{0.0f};
	// not before it moves for the first time
	bool is_mouse_known = false;
	// which the mouse can't leave now
	SDL_Window* mouse_window = nullptr;
	// the building whose place is being chosen, in Rules::techs
	std::optional<uint32_t> building_tech;
	bool is_choosing_ability_target = false;
	// in sim::Rules::powers, if it is the target of one of them
	std::optional<uint32_t> chosen_power;
	// instead of water
	bool is_space = false;
	// chosen by the player instead of by what is around it
	std::optional<uint32_t> gate_direction;
	// of all other buildings, see World::get_building_facing
	uint32_t building_direction = 0;
	int speed;
	bool is_paused = false;
	// none if the player is alone, also after the others are gone
	NetGame* net;
	const bool is_net_game;
	ChatBox chat;
	// for clients
	net::Pacer pacer;
	// how groups are sent, see Ui
	sim::Formation& formation;
	// the host waits for somebody, or a client for the host
	bool is_starved = false;
	float waiting_seconds = 0.0f;
	// in a net game that has gone on without this player
	bool is_catching_up = false;
	bool is_menu_open = false;
	// under the mouse
	FoundOrder hovered_order;
	struct Confirmation
	{
		glm::vec3 position;
		Pointer order;
		float start;
	};
	std::vector<Confirmation> confirmations;
	// of the selected ones, as of a certain tick
	std::map<sim::EntityId, std::vector<sim::Vec2>> ways;
	// of planes that haven't started yet
	std::map<sim::EntityId, std::vector<sim::Vec2>> planned_flights;
	uint64_t ways_tick = UINT64_MAX;
	std::string message;
	float message_end = 0.0f;
	// since when the key for it is held
	std::optional<float> destruction_start;
	bool is_result_hidden = false;
	bool is_end_known = false;
	glm::vec2 last_click{0.0f};
	float last_click_time = -1.0f;
	std::size_t last_group = 0;
	float last_group_time = -1.0f;
	bool is_closing = false;
	OptionsWindow& options;
	SavedGames saved_games;
	std::optional<std::filesystem::path> chosen_game;
	sim::EntityId last_idle_worker = 0;
	// since the last tick
	float tick_seconds = 0.0f;
	float elapsed_seconds = 0.0f;
	Animator animator;
	uint32_t selection_model_index;
	// for the largest buildings, whose ring would be too thick otherwise
	uint32_t large_selection_model_index;
	// the wheat on farms
	std::optional<uint32_t> crops_model_index;
	void add_crops(const DrawnEntity& farm);
	// that of the cliffs, which is always drawn
	std::optional<uint32_t> rock_model_index;
	// see SecondTerrain::bridges
	struct BridgeModels
	{
		uint32_t middle;
		uint32_t end;
	};
	std::vector<BridgeModels> bridge_models;
	// they aren't animated and have no sounds
	formats::GraphicsEntry bridge_graphics{};
	// the finished ones, which units walk on
	struct BridgeDeck
	{
		glm::vec2 middle;
		glm::vec2 span;
		std::pair<float, float> heights;
	};
	std::vector<BridgeDeck> bridge_decks;
	std::vector<render::ModelInstance> instances;
	// a side of a cell where its territory ends
	struct Border
	{
		glm::vec2 start;
		glm::vec2 end;
		uint32_t territory;
	};
	std::vector<Border> borders;
	uint32_t border_model_index = 0;
	// how far each plane leans forwards and sideways, which changes slowly
	std::map<std::size_t, glm::vec2> plane_angles;
	// and how far turrets are turned
	std::map<std::size_t, float> turret_angles;
	// and gates are opened
	std::map<std::size_t, float> door_openings;
	// how long animals have been dead
	std::map<std::size_t, float> carcass_ages;
	// per cell, whether a wall, gate or tower is there
	std::vector<bool> wall_cells;
	std::vector<uint32_t> packed_roads;
	// what they were made of: the roads that are there, those that are not, and the epoch
	std::tuple<std::size_t, std::vector<std::pair<uint32_t, bool>>, uint32_t> known_roads;
	std::optional<glm::vec2> wall_start;
	// an order whose target is chosen with the next click
	std::optional<TargetOrder> target_order;
	// on the small map, where the same click would move the camera
	bool was_order_on_map = false;
	// how each one was drawn last, if it was
	std::vector<std::optional<DrawnEntity>> drawn_entities;
	// What the formation of each unit faces, as they look somewhere else after they have found their places.
	std::map<sim::EntityId, glm::vec2> formation_directions;
	struct Health
	{
		uint32_t hit_points = 0;
		// of its type, which upgrades raise
		uint32_t full_hit_points = 0;
		std::optional<uint64_t> last_healed_tick;
	};
	// by entity, as of the last tick
	std::vector<Health> healths;
	// the same for what doesn't move, from when it was seen last
	std::vector<std::optional<DrawnEntity>> remembered_entities;
	// by entity, and by corner of the map's square
	std::vector<bool> leveled_entities;
	std::vector<bool> leveled_corners;

	const sim::World& get_world() const { return game->get_world(); }
	// whose commands the input gives
	sim::PlayerId get_player() const;
	bool can_command() const;
	// adds a command that the selected ones confirm
	void give_command(sim::Command command);
	void move_camera(const vkte::EventHandler& event_handler, float seconds);
	// from now on; who has nothing else to do takes it up right where they are, and who is on the way does at the destination
	void set_formation(sim::Formation new_formation);
	// a group is sent there, so this is what its formation faces
	void remember_direction(std::span<const sim::EntityId> group, glm::vec2 target);
	// after every tick
	void find_healed();
	// the light of a unit that is being healed, which comes and goes
	glm::vec3 get_healing_tint(std::size_t entity) const;
	// at the edges, the mouse moves the view instead of leaving the window
	void keep_mouse(bool is_kept);
	void give_commands(const vkte::EventHandler& event_handler);
	// what a right click there would do
	FoundOrder find_order(glm::vec2 window_position) const;
	std::optional<FoundOrder> find_target_order(sim::EntityId target) const;
	void give_order(glm::vec2 window_position, bool is_queued);
	// the one that was chosen before its target
	void give_target_order(glm::vec2 ground, std::optional<sim::EntityId> target, bool is_queued);
	std::optional<sim::EntityId> find_guarded(glm::vec2 window_position) const;
	void give_unit_orders(bool is_queued);
	// what new units of a building could do something with
	std::optional<sim::EntityId> find_rally_target(glm::vec2 window_position) const;
	// the selected ones with a key, or go there if it is pressed twice
	void select_group(std::size_t index);
	bool is_landing(glm::vec2 ground) const;
	Pointer find_pointer() const;
	// the closing crosshair where an order was given
	void confirm(glm::vec2 ground, Pointer order);
	void draw_confirmations();
	void show_message(std::string text);
	void draw_message();
	void draw_destruction();
	// where the selected ones go and what they work on
	void add_target_rings();
	// see GameCivilization::region
	uint32_t get_region(sim::PlayerId player) const;
	void find_borders();
	void add_borders();
	// and the lines along which they get there
	std::vector<sim::Vec2> find_shown_flight(sim::EntityId plane);
	void draw_ways();
	void add_ring(glm::vec3 position, float radius, glm::vec3 color);
	void add_ring(sim::EntityId id, glm::vec3 color);
	void give_ground_order(glm::vec2 ground, bool is_queued, std::optional<sim::EntityId> rally_target = std::nullopt);
	// where it is needed
	void use_ability(glm::vec2 target);
	void use_power(glm::vec2 target);
	void stop_placing();
	bool can_place(sim::Vec2 place, uint32_t earlier_count) const { return !find_obstacle(place, earlier_count); }
	// why a building can't be placed there
	std::optional<std::string> find_obstacle(sim::Vec2 place, uint32_t earlier_count) const;
	void select_same_kind();
	GameSounds::Listener get_listener() const { return {.position = camera.get_target(), .distance = camera.get_distance(), .player = get_player()}; }
	// returns whether anybody is in the selected transports
	bool unload(sim::Vec2 target, bool is_queued = false);
	void place_building(bool keeps_going);
	void place_wall();
	bool is_placing_wall() const;
	bool is_placing_gate() const;
	struct GatePlace
	{
		sim::Vec2 position;
		uint32_t direction;
	};
	std::optional<GatePlace> find_gate_place() const;
	bool is_placing_bridge() const;
	struct BridgePlace
	{
		sim::Vec2 position;
		uint32_t direction;
		sim::World::Bridge bridge;
		bool fits;
	};
	// the shortest one over the water at the mouse, unless a direction was chosen
	std::optional<BridgePlace> find_bridge_place() const;
	// built is 1 for a finished one
	std::vector<render::ModelInstance> make_bridge(uint32_t type, glm::vec2 middle, glm::vec2 span, float built) const;
	// the height of the way over it at both ends
	std::pair<float, float> get_bridge_heights(glm::vec2 middle, glm::vec2 span) const;
	void add_gate_ghost(uint32_t type, const GatePlace& place, bool fits);
	// the cells of a wall from where the mouse went down to where it is
	std::vector<sim::Vec2> find_wall_places() const;
	void find_walls();
	// what the ground shows of the roads, with those that are built or placed
	void find_roads();
	bool is_placing_road() const;
	// Walls, gates and towers of the second game, whose walls are pillars with segments between them.
	bool is_second_wall(uint32_t type) const;
	// the version of another part of the wall that belongs to this one
	std::optional<uint32_t> find_second_wall_part(uint32_t type, std::string_view name) const;
	// what is drawn in one cell; the first one stands for all of it
	std::vector<render::ModelInstance> make_second_wall(uint32_t type, sim::PlayerId player, glm::ivec2 cell, const std::function<bool(glm::ivec2)>& has_wall);
	std::optional<render::ModelInstance> make_second_gate(uint32_t type, sim::PlayerId player, glm::vec2 first, glm::vec2 last, float opening);
	std::vector<render::ModelInstance> draw_second_wall(const sim::Entity& entity, std::size_t id, float seconds);
	// which piece connects it to its neighbors, and how it is turned
	std::pair<uint32_t, float> get_wall_look(int64_t x, int64_t y) const;
	// of a part of a gate, by the direction in which it goes on
	static std::pair<uint32_t, float> get_gate_look(sim::Vec2 facing, bool is_tower);
	void run_ticks(float seconds);
	void run_net_ticks(float seconds);
	void take_over(Kept kept);
	// Runs what has happened meanwhile as fast as possible, without showing it. Returns whether there is something left.
	bool catch_up();
	void run_tick(std::vector<sim::Command> commands);
	std::vector<sim::Command> take_computer_commands();
	bool is_stopped() const { return is_paused || (is_menu_open && !net) || (mission && !start.replay && mission->is_waiting()); }
	void toggle_pause();
	void change_speed(int new_speed);
	// throws a std::runtime_error if it leads to a different game
	void resume(const sim::Replay& saved_game);
	void select_idle_worker();
	void send_citizens(sim::Resource resource, uint32_t count);
	// tells who has won or lost one
	void watch_crowns();
	void draw_saved_games();
	void update_instances(float seconds);
	std::optional<uint32_t> find_foundation(const sim::EntityType& type);
	float turn_turret(const sim::Entity& entity, std::size_t id, float seconds);
	void lean(const sim::Entity& plane, std::size_t id, float seconds, glm::mat4& transform);
	void add_ghost();
	void add_ghost_at(uint32_t type, sim::Vec2 place, bool fits, uint32_t look = UINT32_MAX, float angle = 0.0f);
	// makes the ground under new buildings flat, as far as they are seen
	void level_ground();
	// none if it isn't known
	std::optional<uint32_t> get_epoch(sim::PlayerId player) const;
	struct Activity
	{
		Animator::Action action;
		// as in ModelLibrary::find()
		uint32_t look;
	};
	Activity get_activity(const sim::Entity& entity, std::size_t id) const;
	void animate(const sim::Entity& entity, std::size_t id, const formats::GraphicsEntry& graphics, Animator::Action action, float seconds, render::ModelInstance& instance);
	void select(glm::vec2 first_corner, glm::vec2 second_corner, bool add);
	void remove_dead_from_selection();
	std::optional<sim::EntityId> find_entity_at(glm::vec2 window_position, const std::function<bool(sim::EntityId)>& filter = {}) const;
	std::optional<sim::Vec2> find_building_place() const;
	// between the last two ticks
	float get_elevation(uint32_t type) const;
	bool is_submarine(const sim::Entity& entity) const;
	glm::vec3 get_position(const sim::Entity& entity) const;
	// of the ground, or the bridge over it
	float get_height(glm::vec2 position) const;
	float get_ground_height(glm::vec2 position) const;
	std::optional<glm::vec2> find_ground(glm::vec2 window_position) const;
	void draw_health_bars();
	void draw_power_area();
	void draw_menu();
	void draw_result();
	void draw_waiting();
	void draw_lost_game();
	void draw_mission_result(bool is_won);
	// nothing is given away anymore
	bool can_see_statistics() const;
	bool is_watching() const { return mission && mission->is_cinematic(); }
	void update_mission(bool is_watched);
};
} // namespace app
