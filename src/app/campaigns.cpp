#include "app/campaigns.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <format>
#include <fstream>
#include <stdexcept>

#include <spdlog/spdlog.h>

#include "app/match.hpp"
#include "formats/byte_reader.hpp"
#include "formats/jpeg.hpp"

namespace app
{
namespace
{
constexpr std::string_view scenario_extension = ".scn";
// first how to play, then as history goes
constexpr std::array<std::string_view, 8> campaign_order{"EELearningCampaign", "EETheGreeks", "EETheBritish", "EETheGermans", "EETheFuture", "AOCRoman", "AOCPacific", "AOCAsian"};

std::string to_lower(std::string_view text)
{
	std::string result(text);
	std::ranges::transform(result, result.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? char(c - 'A' + 'a') : c; });
	return result;
}

// the files start with the language, such as "een1ve1s_"
std::string_view get_plain_name(std::string_view entry_name)
{
	const std::size_t slash = entry_name.find_last_of('/');
	if (slash != std::string_view::npos) entry_name.remove_prefix(slash + 1);
	const std::size_t separator = entry_name.find('_');
	return separator == std::string_view::npos ? entry_name : entry_name.substr(separator + 1);
}

// "EETheGreeks" is "The Greeks"
std::string make_title(std::string_view file_name)
{
	if (file_name == "AOCRoman") return "The Romans";
	if (file_name == "AOCPacific") return "The Pacific";
	if (file_name == "AOCAsian") return "Asia";
	for (const std::string_view prefix : {"EE", "AOC"})
	{
		if (file_name.starts_with(prefix))
		{
			file_name.remove_prefix(prefix.size());
			break;
		}
	}
	std::string title;
	for (const char c : file_name)
	{
		if (!title.empty() && std::isupper(uint8_t(c)) && !std::isupper(uint8_t(title.back()))) title += ' ';
		title += c;
	}
	return title;
}

const formats::SsaArchive::Entry* find_entry(const formats::SsaArchive& archive, std::string_view directory, std::string_view name)
{
	const std::string wanted = to_lower(name);
	for (const formats::SsaArchive::Entry& entry : archive.get_entries())
	{
		if (entry.name.starts_with(directory) && to_lower(get_plain_name(entry.name)) == wanted) return &entry;
	}
	return nullptr;
}

Campaign read_campaign(const std::filesystem::path& path, formats::GameVersion version)
{
	const formats::SsaArchive archive(path);
	const formats::SsaArchive::Entry* const list = find_entry(archive, "campaigns/", "scenariolist.txt");
	if (!list) throw std::runtime_error("There is no list of scenarios");
	const std::string file_name = path.stem().string();
	Campaign campaign{.version = version, .path = path, .title = make_title(file_name), .missions = {}};
	const std::vector<std::byte> data = archive.read(*list);
	formats::ByteReader reader(data);
	while (reader.get_remaining() > sizeof(uint32_t))
	{
		std::string title = reader.read_string();
		if (!to_lower(title).ends_with(scenario_extension)) continue;
		title.resize(title.size() - scenario_extension.size());
		if (!find_entry(archive, "scenarios/", title + std::string(scenario_extension))) continue;
		campaign.missions.push_back({.match_name = std::format("{}{},{},{}", mission_prefix, uint32_t(version), file_name, to_lower(title)), .title = title});
	}
	if (campaign.missions.empty()) throw std::runtime_error("It has no missions");
	return campaign;
}
} // namespace

std::vector<Campaign> find_campaigns(const std::filesystem::path& game_directory, const std::optional<std::filesystem::path>& expansion_directory)
{
	const auto get_place = [&](const Campaign& campaign) { return std::pair(uint32_t(campaign.version), std::ranges::find(campaign_order, campaign.path.stem().string()) - campaign_order.begin()); };
	std::vector<Campaign> campaigns;
	const auto add = [&](const std::filesystem::path& directory, formats::GameVersion version)
	{
		std::error_code error;
		for (std::filesystem::directory_iterator file(directory / "Data" / "Campaigns", error); !error && file != std::filesystem::directory_iterator(); file.increment(error))
		{
			// the expansion has some of the original's once more
			const bool is_known = std::ranges::any_of(campaigns, [&](const Campaign& campaign) { return campaign.path.filename() == file->path().filename(); });
			if (is_known || to_lower(file->path().extension().string()) != ".ssa") continue;
			try
			{
				campaigns.push_back(read_campaign(file->path(), version));
			}
			catch (const std::exception& e)
			{
				spdlog::warn("The campaign {} can't be read: {}", file->path().string(), e.what());
			}
		}
	};
	add(game_directory, formats::GameVersion::Original);
	if (expansion_directory) add(*expansion_directory, formats::GameVersion::Expansion);
	std::ranges::stable_sort(campaigns, {}, get_place);
	return campaigns;
}

std::optional<std::vector<std::byte>> CampaignFiles::find_sound(std::string_view name) const
{
	const std::string full_name = std::string(name) + (name.contains('.') ? "" : ".mp3");
	const formats::SsaArchive::Entry* const entry = find_entry(archive, "sounds/", full_name);
	if (!entry) return std::nullopt;
	try
	{
		return archive.read(*entry);
	}
	catch (const std::exception& e)
	{
		// the game goes on without it
		spdlog::warn("{}: {}", entry->name, e.what());
		return std::nullopt;
	}
}

std::optional<formats::PixelImage> CampaignFiles::read_picture(const formats::SsaArchive::Entry& entry) const
{
	try
	{
		return formats::read_jpeg(archive.read(entry));
	}
	catch (const std::exception& e)
	{
		spdlog::warn("{}: {}", entry.name, e.what());
		return std::nullopt;
	}
}

std::optional<formats::PixelImage> CampaignFiles::find_picture(std::string_view name) const
{
	if (name.empty()) return std::nullopt;
	const std::string full_name = std::string(name) + (to_lower(name).ends_with(".jpg") ? "" : ".jpg");
	const formats::SsaArchive::Entry* const entry = find_entry(archive, "scenarios/", full_name);
	return entry ? read_picture(*entry) : std::nullopt;
}

std::optional<formats::PixelImage> CampaignFiles::find_background() const
{
	const auto entry = std::ranges::find_if(archive.get_entries(), [](const formats::SsaArchive::Entry& other) { return get_plain_name(other.name).starts_with("background") && other.name.ends_with(".jpg"); });
	return entry == archive.get_entries().end() ? std::nullopt : read_picture(*entry);
}

formats::Scenario CampaignFiles::read_scenario(std::string_view match_name) const
{
	const std::string name = parse_mission(match_name).scenario;
	const formats::SsaArchive::Entry* const entry = find_entry(archive, "scenarios/", name + std::string(scenario_extension));
	if (!entry) throw std::runtime_error(std::format("There is no mission \"{}\"", name));
	return formats::read_scenario(archive.read(*entry));
}

CampaignProgress::CampaignProgress(std::filesystem::path new_file) : file(std::move(new_file))
{
	std::ifstream stream(file);
	for (std::string line; std::getline(stream, line);)
	{
		if (!line.empty()) won_missions.insert(line);
	}
}

void CampaignProgress::add(const std::string& match_name)
{
	if (!won_missions.insert(match_name).second) return;
	std::error_code error;
	std::filesystem::create_directories(file.parent_path(), error);
	// the old ones survive if this fails
	std::filesystem::path new_file = file;
	new_file += ".new";
	std::ofstream stream(new_file, std::ios::trunc);
	for (const std::string& name : won_missions) stream << name << '\n';
	stream.close();
	if (stream) std::filesystem::rename(new_file, file, error);
	if (!stream || error) spdlog::error("{} can't be written", file.string());
}
} // namespace app
