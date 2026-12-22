#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <format>
#include <fstream>
#include <print>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "formats/cem.hpp"
#include "formats/damage_tables.hpp"
#include "formats/graphics_table.hpp"
#include "formats/object_table.hpp"
#include "formats/scenario.hpp"
#include "formats/ssa.hpp"
#include "formats/sst.hpp"
#include "formats/tech_tree.hpp"
#include "formats/terrain_table.hpp"

namespace
{
constexpr std::string_view usage =
	"Usage: asset_tool <command> <archive> ...\n"
	"  list <archive>                          list the entries with their stored sizes\n"
	"  info <archive>                          show the archive's properties\n"
	"  extract <archive> <directory> [prefix]  unpack the entries whose names start with <prefix>\n"
	"  verify <archive>...                     unpack every entry and parse the known formats\n";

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
void parse(std::string_view name, std::span<const std::byte> data)
{
	if (name.ends_with(".sst")) formats::read_sst(data);
	else if (name.ends_with(".cem")) formats::read_cem(data);
	else if (name.ends_with(".scn")) formats::read_scenario(data);
	else if (name.ends_with("/dbgraphics.dat")) formats::read_graphics_table(data);
	else if (name.ends_with("/dbobjects.dat")) formats::read_object_table(data);
	else if (name.ends_with("/dbfamily.dat")) formats::read_family_table(data);
	else if (name.ends_with("/dbweapontohit.dat")) formats::read_weapon_type_table(data);
	else if (name.ends_with("/dbtechtree.dat")) formats::read_tech_tree(data);
	else if (name.ends_with("/dbterrain.dat")) formats::read_terrain_table(data);
}

// returns the number of entries that can't be read
std::size_t verify(const std::filesystem::path& path)
{
	const formats::SsaArchive archive(path);
	std::size_t failure_count = 0;
	std::size_t byte_size = 0;
	for (const formats::SsaArchive::Entry& entry : archive.get_entries())
	{
		try
		{
			const std::vector<std::byte> data = archive.read(entry);
			byte_size += data.size();
			parse(entry.name, data);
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

int run(std::span<const char* const> arguments)
{
	const std::string_view command = arguments.empty() ? "" : arguments[0];
	if (command == "list" && arguments.size() == 2) list(formats::SsaArchive(arguments[1]));
	else if (command == "info" && arguments.size() == 2) show_info(formats::SsaArchive(arguments[1]));
	else if (command == "extract" && (arguments.size() == 3 || arguments.size() == 4)) extract(formats::SsaArchive(arguments[1]), arguments[2], arguments.size() == 4 ? arguments[3] : "");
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
