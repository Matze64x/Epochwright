#pragma once

#include <cstddef>
#include <deque>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "app/mission_screen.hpp"
#include "app/second_mission.hpp"
#include "script/campaign_mission.hpp"

namespace app
{
// For the missions of Empire Earth II, which tell with their events what to show. Their cinematics fly the camera anywhere.
class SecondMissionView : public MissionScreen
{
public:
	// the names are by player
	SecondMissionView(Ui& ui, SoundPlayer& sound_player, const GameRules& rules, std::string_view mission_name, const std::vector<std::string>& player_names, const std::vector<std::optional<uint32_t>>& civilizations, sim::PlayerId player);

	void update(const sim::World& world, RtsCamera& camera, bool is_watched) override;
	void animate(const sim::World& world, RtsCamera& camera, float seconds, bool is_paused) override;
	bool is_waiting() const override { return !dialogs.empty() && dialogs.front().is_pausing && !cinematic; }
	bool shows_map() const override { return is_all_shown; }
	void draw_scene(const sim::World& world, float top) override;
	void draw_windows(const sim::World& world, RtsCamera& camera, float top) override;
	bool close_window() override;

private:
	struct Dialog
	{
		std::string title;
		std::string text;
		bool is_pausing;
	};
	enum class Window : uint8_t
	{
		None,
		Hints,
		History
	};

	const GameRules& rules;
	std::map<std::string, std::string> texts;
	SecondBriefing briefing;
	const std::vector<std::string>& player_names;
	const std::vector<std::optional<uint32_t>>& civilizations;
	std::size_t event_count = 0;
	bool is_all_shown = false;
	std::string subtitle;
	float subtitle_seconds = 0.0f;
	std::deque<Dialog> dialogs;
	Window window = Window::None;
	// what is shown of the cinematic, in seconds, which is a little ahead of the last tick
	float cinematic_seconds = 0.0f;

	std::string get_text(std::string_view key) const;
	std::string get_text(const script::MissionText& text) const;
	std::string get_player_name(double number) const;
	void show(const script::MissionEvent& event, const script::CampaignMission& mission, RtsCamera& camera, bool is_watched);
	void play_voice(const std::string& name);
	// a place that it is about, one after another
	std::vector<glm::vec2> find_targets(const script::MissionObjective& objective, const script::CampaignMission& mission, const sim::World& world) const;
	void show_targets(const script::MissionObjective& objective, const script::CampaignMission& mission, const sim::World& world, RtsCamera* camera);
	void fly(const script::CampaignMission& mission, const sim::World& world, RtsCamera& camera) const;
	void draw_dialog();
};
} // namespace app
