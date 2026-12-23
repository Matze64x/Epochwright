#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <format>
#include <fstream>
#include <memory>
#include <print>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "formats/cem.hpp"
#include "formats/civilization_tables.hpp"
#include "formats/damage_tables.hpp"
#include "formats/effect_tables.hpp"
#include "formats/game_version.hpp"
#include "formats/graphics_table.hpp"
#include "formats/music.hpp"
#include "formats/object_table.hpp"
#include "formats/scenario.hpp"
#include "formats/ssa.hpp"
#include "formats/sst.hpp"
#include "formats/tech_tree.hpp"
#include "formats/terrain_table.hpp"
#include "music/piece.hpp"
#include "music/player.hpp"

namespace
{
constexpr std::string_view usage =
	"Usage: asset_tool <command> <archive> ...\n"
	"  list <archive>                          list the entries with their stored sizes\n"
	"  info <archive>                          show the archive's properties\n"
	"  extract <archive> <directory> [prefix]  unpack the entries whose names start with <prefix>\n"
	"  verify <archive>...                     unpack every entry and parse the known formats\n"
	"  music <archive> <name> <file> [moods]   write a piece of music from the directory next to the archive as a WAV file; each mood\n"
	"                                          (0 calm, 1 tense, 2 battle) lasts a minute, and by default it plays until its end\n";

// entry names come from the archive, so they must not lead out of the target directory
std::filesystem::path to_relative_path(const std::string& name)
{
	const std::filesystem::path path(std::u8string(name.begin(), name.end()));
	const bool leaves_directory = std::ranges::any_of(path, [](const std::filesystem::path& part) { return part == ".."; });
	if (path.empty() || path.has_root_path() || leaves_directory || name.contains(':')) throw std::runtime_error(std::format("Refusing to write the entry \"{}\"", name));
	return path;
}

void list(const formats::SsaArchive& archive)
{
	for (const formats::SsaArchive::Entry& entry : archive.get_entries()) std::println("{:>10}  {}", entry.byte_size, entry.name);
}

void show_info(const formats::SsaArchive& archive)
{
	std::println("{} entries", archive.get_entries().size());
	for (const formats::SsaArchive::Property& property : archive.get_properties()) std::println("{}: {}", property.name, property.value);
}

void extract(const formats::SsaArchive& archive, const std::filesystem::path& directory, std::string_view prefix)
{
	std::size_t count = 0;
	for (const formats::SsaArchive::Entry& entry : archive.get_entries())
	{
		if (!entry.name.starts_with(prefix)) continue;
		const std::filesystem::path path = directory / to_relative_path(entry.name);
		std::filesystem::create_directories(path.parent_path());
		const std::vector<std::byte> data = archive.read(entry);
		std::ofstream file(path, std::ios::binary);
		file.write(reinterpret_cast<const char*>(data.data()), std::streamsize(data.size()));
		file.close();
		if (!file) throw std::runtime_error(std::format("Failed to write {}", path.string()));
		count++;
	}
	std::println("Extracted {} entries", count);
}

// throws if the data has a known format but isn't valid
void parse(std::string_view name, std::span<const std::byte> data, formats::GameVersion version)
{
	if (name.ends_with(".sst")) formats::read_sst(data);
	else if (name.starts_with("textures/") && name.ends_with(".tga")) formats::read_tga_texture(data);
	else if (name.ends_with(".cem")) formats::read_cem(data);
	else if (name.ends_with(".scn")) formats::read_scenario(data);
	else if (name.ends_with("/dbgraphics.dat")) formats::read_graphics_table(data);
	else if (name.ends_with("/dbobjects.dat")) formats::read_object_table(data, version);
	else if (name.ends_with("/dbfamily.dat")) formats::read_family_table(data);
	else if (name.ends_with("/dbweapontohit.dat")) formats::read_weapon_type_table(data);
	else if (name.ends_with("/dbtechtree.dat")) formats::read_tech_tree(data, version);
	else if (name.ends_with("/dbcivilization.dat")) formats::read_bonus_table(data, version);
	else if (name.ends_with("/dbcivpowers.dat")) formats::read_power_table(data);
	else if (name.ends_with(".civ")) formats::read_civilization(data);
	else if (name.ends_with("/dbeffects.dat")) formats::read_effect_table(data, version);
	else if (name.ends_with("/dbterrain.dat")) formats::read_terrain_table(data);
}

// returns the number of entries that can't be read
std::size_t verify(const std::filesystem::path& path)
{
	const formats::SsaArchive archive(path);
	// only it has this table
	const formats::GameVersion version = archive.find("db/dbcivpowers.dat") ? formats::GameVersion::Expansion : formats::GameVersion::Original;
	std::size_t failure_count = 0;
	std::size_t byte_size = 0;
	for (const formats::SsaArchive::Entry& entry : archive.get_entries())
	{
		try
		{
			const std::vector<std::byte> data = archive.read(entry);
			byte_size += data.size();
			parse(entry.name, data, version);
		}
		catch (const std::exception& e)
		{
			std::println(stderr, "{}: {}", entry.name, e.what());
			failure_count++;
		}
	}
	std::println("{}: {} entries, {} bytes unpacked, {} failures", path.filename().string(), archive.get_entries().size(), byte_size, failure_count);
	return failure_count;
}

void write_wav(const std::filesystem::path& path, std::span<const float> samples, uint32_t sample_rate)
{
	std::ofstream file(path, std::ios::binary);
	const auto write = [&](uint32_t value, int byte_count)
	{
		for (int i = 0; i < byte_count; i++) file.put(char(value >> 8 * i & 255));
	};
	const uint32_t byte_size = uint32_t(samples.size() * 2);
	file << "RIFF";
	write(36 + byte_size, 4);
	file << "WAVEfmt ";
	write(16, 4);
	write(1, 2);
	write(2, 2);
	write(sample_rate, 4);
	write(sample_rate * 4, 4);
	write(4, 2);
	write(16, 2);
	file << "data";
	write(byte_size, 4);
	for (const float sample : samples) write(uint32_t(int32_t(std::lround(sample * 32767.0f))), 2);
	file.close();
	if (!file) throw std::runtime_error(std::format("Failed to write {}", path.string()));
}

void render_music(const std::filesystem::path& archive_path, std::string_view name, const std::filesystem::path& path, std::string_view moods)
{
	constexpr int sample_rate = 44100;
	constexpr std::size_t max_seconds = 1800;
	const formats::SsaArchive archive(archive_path);
	const formats::SsaArchive::Entry* const table = archive.find("db/dbmusic.dat");
	if (!table) throw std::runtime_error("The archive has no table of music");
	const std::vector<formats::MusicEntry> entries = formats::read_music_table(archive.read(*table));
	const auto entry = std::ranges::find(entries, name, &formats::MusicEntry::segment_file);
	if (entry == entries.end())
	{
		for (const formats::MusicEntry& other : entries) std::println("{}", other.segment_file);
		throw std::runtime_error("There is no such piece, only those above");
	}
	const auto piece = std::make_shared<const music::Piece>(music::load_piece(archive_path.parent_path() / "Music", *entry, music::load_system_instruments()));
	music::Player player(piece, 1, sample_rate);
	std::vector<float> samples;
	for (std::size_t second = 0; second < max_seconds && !player.is_finished(); second++)
	{
		if (!moods.empty() && second / 60 >= moods.size()) break;
		if (!moods.empty()) player.set_mood(music::Mood(std::clamp(moods[second / 60] - '0', 0, 2)));
		samples.resize(samples.size() + 2 * sample_rate);
		player.render(std::span(samples).last(2 * sample_rate));
	}
	write_wav(path, samples, sample_rate);
	for (const std::size_t pattern : player.get_played_patterns()) std::println("{} ({} bars)", piece->style.patterns[pattern].name, piece->style.patterns[pattern].bar_count);
}

int run(std::span<const char* const> arguments)
{
	const std::string_view command = arguments.empty() ? "" : arguments[0];
	if (command == "list" && arguments.size() == 2) list(formats::SsaArchive(arguments[1]));
	else if (command == "info" && arguments.size() == 2) show_info(formats::SsaArchive(arguments[1]));
	else if (command == "extract" && (arguments.size() == 3 || arguments.size() == 4)) extract(formats::SsaArchive(arguments[1]), arguments[2], arguments.size() == 4 ? arguments[3] : "");
	else if (command == "music" && (arguments.size() == 4 || arguments.size() == 5)) render_music(arguments[1], arguments[2], arguments[3], arguments.size() == 5 ? arguments[4] : "");
	else if (command == "verify" && arguments.size() >= 2)
	{
		std::size_t failure_count = 0;
		for (const char* const path : arguments.subspan(1)) failure_count += verify(path);
		if (failure_count > 0) return EXIT_FAILURE;
	}
	else
	{
		std::print(stderr, "{}", usage);
		return EXIT_FAILURE;
	}
	return EXIT_SUCCESS;
}
} // namespace

int main(int argc, char** argv)
{
	try
	{
		return run(std::span<const char* const>(argv, std::size_t(argc)).subspan(argc > 0 ? 1 : 0));
	}
	catch (const std::exception& e)
	{
		std::println(stderr, "{}", e.what());
		return EXIT_FAILURE;
	}
}
