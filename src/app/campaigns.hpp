#pragma once

#include <filesystem>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "formats/game_version.hpp"
#include "formats/scenario.hpp"
#include "formats/ssa.hpp"
#include "formats/sst.hpp"

namespace app
{
struct Campaign
{
	struct Mission
	{
		// see make_match()
		std::string match_name;
		// for the player
		std::string title;
	};

	formats::GameVersion version;
	std::filesystem::path path;
	std::string title;
	// in the order in which they are played
	std::vector<Mission> missions;
};

// the original's and those of the expansion, if there is one; what can't be read is left out
std::vector<Campaign> find_campaigns(const std::filesystem::path& game_directory, const std::optional<std::filesystem::path>& expansion_directory);

// What belongs to the missions of a campaign. Throws a std::runtime_error if there is no such file.
class CampaignFiles
{
public:
	explicit CampaignFiles(const std::filesystem::path& path) : archive(path) {}

	// by their names in the scripts, with or without an extension
	std::optional<std::vector<std::byte>> find_sound(std::string_view name) const;
	std::optional<formats::PixelImage> find_picture(std::string_view name) const;
	// behind the texts of the campaign
	std::optional<formats::PixelImage> find_background() const;
	formats::Scenario read_scenario(std::string_view match_name) const;

private:
	formats::SsaArchive archive;

	std::optional<formats::PixelImage> read_picture(const formats::SsaArchive::Entry& entry) const;
};

// which missions the player has won
class CampaignProgress
{
public:
	explicit CampaignProgress(std::filesystem::path file);

	bool is_won(const std::string& match_name) const { return won_missions.contains(match_name); }
	void add(const std::string& match_name);

private:
	std::filesystem::path file;
	std::set<std::string> won_missions;
};
} // namespace app
