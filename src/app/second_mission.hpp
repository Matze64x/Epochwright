#pragma once

#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "app/campaigns.hpp"
#include "app/game_data.hpp"
#include "app/game_setup.hpp"
#include "app/match.hpp"
#include "script/campaign_mission.hpp"

namespace app
{
// The campaigns of Empire Earth II, in the order of the game. Their missions are named "mission:2,<campaign>,<mission>".
std::vector<Campaign> find_second_campaigns(const SecondGameModels& tables, const std::map<std::string, std::string>& texts);
// What the player reads before the mission, and its picture; empty if there is none.
struct SecondBriefing
{
	std::string title;
	std::string text;
	std::string hints;
	std::string victory;
	std::string loss;
	std::string history;
	// a name for SecondGameModels::load_sprite()
	std::string picture;
};
SecondBriefing read_second_briefing(const SecondGameModels& tables, const std::map<std::string, std::string>& texts, std::string_view mission);
// throws a std::runtime_error if there is no such mission
Match make_second_mission(const GameData& data, const GameRules& rules, const MissionName& name);
// without the tags for colors that some have; the key itself if there is no such text
std::string get_plain_text(const std::map<std::string, std::string>& texts, std::string_view key);
} // namespace app
