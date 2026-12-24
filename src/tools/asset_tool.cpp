#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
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
#include "formats/ddf.hpp"
#include "formats/xml.hpp"
#include "formats/effect_tables.hpp"
#include "formats/game_version.hpp"
#include "formats/graphics_table.hpp"
#include "formats/music.hpp"
#include "formats/nif.hpp"
#include "formats/object_table.hpp"
#include "formats/scenario.hpp"
#include "formats/second_map.hpp"
#include "formats/ssa.hpp"
#include "formats/sst.hpp"
#include "formats/tech_tree.hpp"
#include "formats/terrain_table.hpp"
#include "formats/zip.hpp"
#include "music/piece.hpp"
#include "music/player.hpp"

namespace
{
constexpr std::string_view usage =
	"Usage: asset_tool <command> <archive> ...\n"
	"Archives are those of the first game (.ssa) and those of its successors (.zip).\n"
	"  list <archive>                          list the entries with their stored sizes\n"
	"  info <archive>                          show the properties of an SSA archive\n"
	"  extract <archive> <directory> [prefix]  unpack the entries whose names start with <prefix>\n"
	"  verify <archive>...                     unpack every entry and parse the known formats\n"
	"  verify-map <map>...                     read maps of the second game (maps/*.map, scenario/*.scn) and tell what is in them\n"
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

bool is_zip(const std::filesystem::path& path)
{
	std::array<char, 2> magic{};
	std::ifstream(path, std::ios::binary).read(magic.data(), std::streamsize(magic.size()));
	return magic == std::array{'P', 'K'};
}

// calls the function with the archive, of whichever kind it is
template<class Function>
auto with_archive(const std::filesystem::path& path, Function function)
{
	return is_zip(path) ? function(formats::ZipArchive(path)) : function(formats::SsaArchive(path));
}

template<class Archive>
void list(const Archive& archive)
{
	for (const auto& entry : archive.get_entries()) std::println("{:>10}  {}", entry.byte_size, entry.name);
}

void show_info(const formats::SsaArchive& archive)
{
	std::println("{} entries", archive.get_entries().size());
	for (const formats::SsaArchive::Property& property : archive.get_properties()) std::println("{}: {}", property.name, property.value);
}

template<class Archive>
void extract(const Archive& archive, const std::filesystem::path& directory, std::string_view prefix)
{
	std::size_t count = 0;
	for (const auto& entry : archive.get_entries())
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
	else if (name.ends_with(".nifcache") || name.ends_with(".nif")) formats::read_nif_model(data);
	else if (name.ends_with(".ddf")) formats::read_ddf(std::string_view(reinterpret_cast<const char*>(data.data()), data.size()));
	else if (name.ends_with(".xml")) formats::read_xml(std::string_view(reinterpret_cast<const char*>(data.data()), data.size()));
	else if (name.ends_with(".kf")) formats::read_nif_animations(data);
	else if (name.ends_with(".texcache")) formats::read_nif_texture(data);
}

// returns the number of entries that can't be read
template<class Archive>
std::size_t verify(const std::filesystem::path& path, const Archive& archive)
{
	// only it has this table
	const formats::GameVersion version = archive.find("db/dbcivpowers.dat") ? formats::GameVersion::Expansion : formats::GameVersion::Original;
	std::size_t failure_count = 0;
	std::size_t byte_size = 0;
	for (const auto& entry : archive.get_entries())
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

std::size_t verify_map(const std::filesystem::path& path)
{
	std::ifstream file(path, std::ios::binary);
	std::vector<char> data{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
	try
	{
		const formats::SecondMap map = formats::read_second_map(std::as_bytes(std::span(data)));
		std::println("{}: {}x{}, {}, {} cliffs, {} territories, {} starts, {} units, {} trees", path.filename().string(), map.width, map.height, map.climate, map.cliffs.size(), map.territory_count, map.start_positions.size(), map.units.size(), map.trees.size());
		return 0;
	}
	catch (const std::exception& e)
	{
		std::println(stderr, "{}: {}", path.string(), e.what());
		return 1;
	}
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
	if (command == "list" && arguments.size() == 2) with_archive(arguments[1], [](const auto& archive) { list(archive); });
	else if (command == "info" && arguments.size() == 2) show_info(formats::SsaArchive(arguments[1]));
	else if (command == "extract" && (arguments.size() == 3 || arguments.size() == 4)) with_archive(arguments[1], [&](const auto& archive) { extract(archive, arguments[2], arguments.size() == 4 ? arguments[3] : ""); });
	else if (command == "music" && (arguments.size() == 4 || arguments.size() == 5)) render_music(arguments[1], arguments[2], arguments[3], arguments.size() == 5 ? arguments[4] : "");
	else if (command == "verify-map" && arguments.size() >= 2)
	{
		std::size_t failure_count = 0;
		for (const char* const path : arguments.subspan(1)) failure_count += verify_map(path);
		if (failure_count > 0) return EXIT_FAILURE;
	}
	else if (command == "verify" && arguments.size() >= 2)
	{
		std::size_t failure_count = 0;
		for (const char* const path : arguments.subspan(1)) failure_count += with_archive(path, [&](const auto& archive) { return verify(path, archive); });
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
