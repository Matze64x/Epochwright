#include "formats/second_map.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <format>
#include <fstream>
#include <iterator>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <utility>

#include "formats/byte_reader.hpp"
#include "formats/error.hpp"
#include "formats/zip.hpp"

namespace formats
{
namespace
{
constexpr std::string_view magic = "LChunkFile";
// after the magic and a checksum
constexpr std::size_t first_chunk_offset = 14;
constexpr std::size_t name_byte_size = 4;
constexpr uint32_t no_offset = 0xffffffff;
constexpr uint32_t max_depth = 16;
// the largest of the game's maps has 450 x 322 cells
constexpr uint32_t max_map_size = 1024;
constexpr uint32_t max_player_count = 64;
constexpr float positions_per_cell = 128.0f;
// The ground of the third game: up to four kinds of terrain lie on top of each other. Its names follow this number.
constexpr std::size_t layer_count = 4;
constexpr uint8_t no_layer = 63;
constexpr std::array<std::byte, 4> names_mark{std::byte(0xed), std::byte(0x5f), std::byte(0x84), std::byte(0)};
constexpr std::string_view zip_magic = "PK";

struct Chunk
{
	std::string name;
	// up to its first child, or all if there is none
	std::span<const std::byte> data;
	std::vector<Chunk> children;
	// what is before each of its children but the first one
	std::vector<std::span<const std::byte>> gaps;

	const Chunk* find(std::string_view child_name) const
	{
		const auto it = std::ranges::find(children, child_name, &Chunk::name);
		return it == children.end() ? nullptr : &*it;
	}
	const Chunk& get(std::string_view child_name) const
	{
		const Chunk* const child = find(child_name);
		if (!child) throw FormatError(std::format("The map has no \"{}\"", child_name));
		return *child;
	}
};

// the chunk at the offset and its siblings
std::vector<Chunk> read_chunks(std::span<const std::byte> file, std::size_t offset, uint32_t depth, std::vector<std::span<const std::byte>>& gaps)
{
	if (depth > max_depth) throw FormatError("The map has too many chunks within each other");
	std::vector<Chunk> chunks;
	std::size_t last_end = offset;
	while (true)
	{
		if (offset > file.size()) throw FormatError("The map has a chunk after its end");
		ByteReader reader(file.subspan(offset));
		Chunk& chunk = chunks.emplace_back();
		chunk.name = to_utf8(reader.read_bytes(name_byte_size));
		const std::size_t end = reader.read_u32();
		// the version, always 1
		reader.read_u32();
		const uint32_t next = reader.read_u32();
		const uint32_t child = reader.read_u32();
		const std::size_t data_start = offset + reader.get_position();
		const std::size_t data_end = child == no_offset ? end : child;
		// everything follows what refers to it, so this ends
		if (end > file.size() || data_end < data_start || data_end > end || (next != no_offset && next < end)) throw FormatError(std::format("The map's chunk \"{}\" has an invalid size", chunk.name));
		chunk.data = file.subspan(data_start, data_end - data_start);
		if (child != no_offset) chunk.children = read_chunks(file.first(end), child, depth + 1, chunk.gaps);
		if (chunks.size() > 1) gaps.push_back(file.subspan(last_end, offset - last_end));
		last_end = end;
		if (next == no_offset) return chunks;
		offset = next;
	}
}

// a length of 16 bits, then the characters
std::string read_text(ByteReader& reader)
{
	const std::size_t length = reader.read_u16();
	return to_utf8(reader.read_bytes(length));
}

void check_count(const ByteReader& reader, std::size_t count, std::size_t element_byte_size)
{
	if (count > reader.get_remaining() / element_byte_size) throw FormatError(std::format("The map has too little data for {} elements", count));
}

std::array<float, 2> check_position(const SecondMap& map, float x, float y)
{
	return {std::clamp(x, 0.0f, float(map.width)), std::clamp(y, 0.0f, float(map.height))};
}

void read_terrain(const Chunk& chunk, SecondMap& map)
{
	ByteReader reader(chunk.data);
	const uint32_t column_count = reader.read_u32();
	const uint32_t row_count = reader.read_u32();
	if (column_count < 2 || row_count < 2 || column_count > max_map_size + 1 || row_count > max_map_size + 1) throw FormatError(std::format("The map has an invalid size of {}x{}", column_count, row_count));
	map.width = column_count - 1;
	map.height = row_count - 1;
	const std::size_t corner_count = std::size_t(column_count) * row_count;
	check_count(reader, corner_count, sizeof(float) + sizeof(uint16_t) + sizeof(uint32_t));
	map.heights.resize(corner_count);
	for (float& height : map.heights) height = reader.read_f32();
	map.terrain_indices.resize(corner_count);
	for (uint16_t& index : map.terrain_indices) index = reader.read_u16();
	// the color that each corner is tinted in, which is always a neutral gray
	reader.read_bytes(corner_count * sizeof(uint32_t));
	map.climate = read_text(reader);

	const uint32_t cliff_count = reader.read_u32();
	check_count(reader, cliff_count, 12);
	for (uint32_t i = 0; i < cliff_count; i++)
	{
		SecondMap::Cliff cliff{.x = reader.read_u16(), .y = 0, .sides = {}};
		cliff.y = reader.read_u16();
		if (cliff.x >= map.width || cliff.y >= map.height) throw FormatError("The map has a cliff outside of it");
		const std::array<uint8_t, 2> sides{reader.read_u8(), reader.read_u8()};
		for (std::size_t side = 0; side < cliff.sides.size(); side++)
		{
			// a signed number of four bits
			const int value = (sides[side / 2] >> (side % 2 * 4)) & 15;
			cliff.sides[side] = int8_t(value < 8 ? value : value - 16);
		}
		// how it is cut into triangles, and its kind of terrain
		reader.read_bytes(6);
		map.cliffs.push_back(cliff);
	}
	// always 0
	reader.read_u32();
	const uint32_t name_count = reader.read_u32();
	check_count(reader, name_count, sizeof(uint16_t));
	for (uint32_t i = 0; i < name_count; i++) map.terrain_names.push_back(read_text(reader));
	if (std::ranges::any_of(map.terrain_indices, [&](uint16_t index) { return index >= name_count; })) throw FormatError("The map has a kind of terrain without a name");
}

void read_territories(const Chunk& chunk, SecondMap& map)
{
	ByteReader reader(chunk.data);
	// whether there are any
	if (reader.read_u8() == 0) return;
	map.territory_count = reader.read_u32();
	// unknown, always 1
	reader.read_u8();
	const std::size_t cell_count = std::size_t(map.width) * map.height;
	check_count(reader, cell_count, sizeof(int32_t));
	map.territories.resize(cell_count);
	for (int32_t& territory : map.territories)
	{
		territory = int32_t(reader.read_u32());
		if (territory < -1 || territory > int32_t(map.territory_count)) throw FormatError("The map has a cell in a territory that doesn't exist");
	}
}

// Which of the layers a small cell mostly shows. The last one is at the bottom; the others have a bit for each corner that they cover.
uint8_t find_top_layer(std::span<const std::byte> layers, std::span<const std::byte> covers)
{
	constexpr std::byte corners{15};
	constexpr int most = 2;
	for (std::size_t i = 0; i < layer_count; i++)
	{
		const uint8_t layer = std::to_integer<uint8_t>(layers[i]);
		const bool is_seen = i + 1 == layer_count || std::popcount(std::to_integer<uint8_t>(covers[i] & corners)) >= most;
		if (layer != no_layer && is_seen) return layer;
	}
	throw FormatError("The map has a place without terrain");
}

void read_third_terrain(const Chunk& chunk, SecondMap& map)
{
	ByteReader reader(chunk.data);
	reader.read_u32();
	const uint32_t column_count = reader.read_u32();
	const uint32_t row_count = reader.read_u32();
	const uint32_t detail = reader.read_u32();
	// how large the parts of a cell are, and a number that is always the same
	reader.read_bytes(5 * sizeof(uint32_t));
	if (detail == 0 || detail > 16 || column_count < 2 || row_count < 2 || (column_count - 1) % detail != 0 || (row_count - 1) % detail != 0 || (column_count - 1) / detail > max_map_size || (row_count - 1) / detail > max_map_size)
	{
		throw FormatError(std::format("The map has an invalid size of {}x{} with {} per cell", column_count, row_count, detail));
	}
	map.width = (column_count - 1) / detail;
	map.height = (row_count - 1) / detail;
	const std::size_t corner_count = std::size_t(column_count) * row_count;
	// layers, which corners they cover, and how bright they are
	constexpr std::size_t place_byte_size = 3 * layer_count;
	const std::size_t place_count = std::size_t(column_count - 1) * (row_count - 1);
	check_count(reader, corner_count, sizeof(float));
	std::vector<float> heights(corner_count);
	for (float& height : heights) height = reader.read_f32();
	const std::span<const std::byte> places = reader.read_bytes(place_count * place_byte_size);
	for (uint32_t y = 0; y < row_count; y += detail)
	{
		for (uint32_t x = 0; x < column_count; x += detail)
		{
			map.heights.push_back(heights[std::size_t(y) * column_count + x]);
			const std::size_t place = std::size_t(std::min(y, row_count - 2)) * (column_count - 1) + std::min(x, column_count - 2);
			const std::span<const std::byte> layers = places.subspan(place * place_byte_size, 2 * layer_count);
			map.terrain_indices.push_back(find_top_layer(layers.first(layer_count), layers.subspan(layer_count)));
		}
	}
	// what light and shadows are like comes before the names, and much that only is for drawing after them
	const std::span<const std::byte> rest = reader.read_bytes(reader.get_remaining());
	const auto mark = std::ranges::search(rest, names_mark);
	if (mark.empty()) throw FormatError("The map has no names for its terrain");
	ByteReader names(rest.subspan(std::size_t(mark.end() - rest.begin())));
	map.climate = read_text(names);
	const uint32_t name_count = names.read_u32();
	check_count(names, name_count, sizeof(uint16_t));
	for (uint32_t i = 0; i < name_count; i++) map.terrain_names.push_back(read_text(names));
	if (std::ranges::any_of(map.terrain_indices, [&](uint16_t index) { return index >= name_count; })) throw FormatError("The map has a kind of terrain without a name");
}

void read_sites(const Chunk& chunk, SecondMap& map)
{
	using Kind = SecondMap::Site::Kind;
	constexpr std::array<std::pair<std::string_view, Kind>, 5> kinds{{{"PsPl", Kind::Village}, {"PsMn", Kind::Mine}, {"PsQu", Kind::Quarry}, {"PsFr", Kind::Forest}, {"PsSc", Kind::Fish}}};
	for (const auto& [name, kind] : kinds)
	{
		const Chunk* const list = chunk.find(name);
		for (std::size_t i = 0; list && i < list->children.size(); i++)
		{
			ByteReader reader(list->children[i].data);
			const float x = reader.read_f32();
			const float y = reader.read_f32();
			const std::array<float, 2> position = check_position(map, x, y);
			if (kind != Kind::Village)
			{
				map.sites.push_back({.kind = kind, .position = position});
				continue;
			}
			// its number, an unknown one, and what it is for
			reader.read_bytes(2 * sizeof(uint32_t));
			constexpr std::array<uint32_t, 2> start_kinds{3, 5};
			if (std::ranges::contains(start_kinds, reader.read_u32())) map.start_positions.push_back({.player = uint32_t(map.start_positions.size()) + 1, .position = position});
			else map.sites.push_back({.kind = kind, .position = position});
		}
	}
}

void read_third_trees(const Chunk& chunk, SecondMap& map)
{
	ByteReader reader(chunk.data);
	// the map's size again
	reader.read_bytes(2 * sizeof(uint32_t));
	const uint32_t count = reader.read_u32();
	check_count(reader, count, 13);
	map.trees.reserve(count);
	for (uint32_t i = 0; i < count; i++)
	{
		const float x = float(reader.read_u16()) / positions_per_cell;
		const float y = float(reader.read_u16()) / positions_per_cell;
		// how large it is and how it is turned
		reader.read_bytes(2 * sizeof(uint16_t));
		const std::string name = read_text(reader);
		// unknown, nearly always the same
		reader.read_bytes(3);
		const auto it = std::ranges::find(map.tree_names, name);
		const uint32_t type = uint32_t(it - map.tree_names.begin());
		if (it == map.tree_names.end()) map.tree_names.push_back(name);
		map.trees.push_back({.type = type, .position = check_position(map, x, y)});
	}
}

void read_trees(const Chunk& chunk, SecondMap& map)
{
	ByteReader reader(chunk.data);
	// the map's size again
	reader.read_bytes(2 * sizeof(uint32_t));
	const uint32_t count = reader.read_u32();
	check_count(reader, count, 9);
	map.trees.reserve(count);
	for (uint32_t i = 0; i < count; i++)
	{
		const float x = float(reader.read_u16()) / positions_per_cell;
		const float y = float(reader.read_u16()) / positions_per_cell;
		const std::string name = read_text(reader);
		// unknown, nearly always the same
		reader.read_bytes(3);
		const auto it = std::ranges::find(map.tree_names, name);
		const uint32_t type = uint32_t(it - map.tree_names.begin());
		if (it == map.tree_names.end()) map.tree_names.push_back(name);
		map.trees.push_back({.type = type, .position = check_position(map, x, y)});
	}
}

SecondMap::Unit read_unit(const Chunk& chunk, const SecondMap& map)
{
	ByteReader reader(chunk.data);
	SecondMap::Unit unit{};
	unit.id = reader.read_u32();
	const float x = reader.read_f32();
	const float y = reader.read_f32();
	unit.position = check_position(map, x, y);
	// always 1, like what follows the angle
	reader.read_f32();
	unit.angle = reader.read_f32();
	reader.read_f32();
	unit.type = read_text(reader);
	constexpr uint32_t player_shift = 27;
	unit.player = unit.id >> player_shift;
	// abilities have no names, but only roads, bridges and walls have one with this size
	constexpr std::size_t neighbor_count = 4;
	constexpr std::size_t connection_size = sizeof(float) + neighbor_count * sizeof(uint32_t) + 1;
	constexpr uint32_t no_unit = 0xffffffff;
	const auto ability = std::ranges::find_if(chunk.children, [](const Chunk& child) { return child.name == "UAbD" && child.data.size() == connection_size; });
	if (ability == chunk.children.end()) return unit;
	ByteReader connection(ability->data);
	unit.connection.emplace().length = connection.read_f32();
	for (std::size_t i = 0; i < neighbor_count; i++)
	{
		if (const uint32_t neighbor = connection.read_u32(); neighbor != no_unit) unit.connection->neighbors.push_back(neighbor);
	}
	return unit;
}

void read_start_positions(const Chunk& chunk, SecondMap& map)
{
	for (const Chunk& child : chunk.children)
	{
		if (child.name != "SPos") continue;
		ByteReader reader(child.data);
		const float x = reader.read_f32();
		const float y = reader.read_f32();
		map.start_positions.push_back({.player = reader.read_u32(), .position = check_position(map, x, y)});
	}
}

// The children of some chunks have names, which are before them: the first one after the count, the others in the gaps.
std::vector<std::string> read_child_names(const Chunk& chunk)
{
	std::vector<std::string> names;
	if (chunk.children.empty()) return names;
	ByteReader first(chunk.data);
	first.read_u32();
	names.push_back(read_text(first));
	for (const std::span<const std::byte> gap : chunk.gaps)
	{
		ByteReader reader(gap);
		names.push_back(read_text(reader));
	}
	return names;
}

template<std::size_t N>
std::array<float, N> read_floats(ByteReader& reader)
{
	std::array<float, N> values{};
	for (float& value : values) value = reader.read_f32();
	return values;
}

std::vector<SecondMap::Name> read_names(const Chunk& map_chunk, std::string_view chunk_name)
{
	std::vector<SecondMap::Name> names;
	const Chunk* const chunk = map_chunk.find(chunk_name);
	if (!chunk) return names;
	ByteReader reader(chunk->data);
	const uint32_t count = reader.read_u32();
	check_count(reader, count, 6);
	for (uint32_t i = 0; i < count; i++)
	{
		std::string name = read_text(reader);
		names.push_back({.name = std::move(name), .id = reader.read_u32()});
	}
	return names;
}

SecondMap::Player read_player(const Chunk& chunk)
{
	ByteReader reader(chunk.data);
	SecondMap::Player player{};
	player.id = reader.read_u32();
	player.civilization = int32_t(reader.read_u32());
	// unknown, always 0
	reader.read_u8();
	player.leader = read_text(reader);
	// unknown, mostly 35
	reader.read_f32();
	player.color = reader.read_u32();
	player.name = read_text(reader);
	// the same without a key, if there is one
	constexpr uint16_t no_text = 0xffff;
	// older ones only have a byte there that says whether it is a key
	constexpr std::size_t old_rest = 9;
	if (reader.get_remaining() == old_rest) reader.read_u8();
	else if (const uint16_t length = reader.read_u16(); length != no_text)
	{
		const std::string name = to_utf8(reader.read_bytes(length));
		if (player.name.empty()) player.name = name;
	}
	player.is_computer = reader.read_u32() != 0;
	// its technologies: the player, the epoch, the civilization, and the epoch again
	if (const Chunk* const techs = chunk.find("TeTr"))
	{
		ByteReader tech_reader(techs->data);
		tech_reader.read_u32();
		player.epoch = tech_reader.read_u32();
	}
	return player;
}

void read_areas(const Chunk& chunk, SecondMap& map)
{
	const std::vector<std::string> names = read_child_names(chunk);
	for (std::size_t i = 0; i < chunk.children.size(); i++)
	{
		ByteReader reader(chunk.children[i].data);
		const uint32_t kind = reader.read_u32();
		if (kind > 1) throw FormatError("The map has an area of an unknown shape");
		SecondMap::Area area{.name = names[i], .center = read_floats<2>(reader), .size = {}, .angle = 0.0f, .is_circle = kind == 0};
		if (area.is_circle)
		{
			const float radius = reader.read_f32();
			area.size = {radius, radius};
		}
		else
		{
			area.size = read_floats<2>(reader);
			area.angle = reader.read_f32();
		}
		map.areas.push_back(std::move(area));
	}
}

SecondMap::Shot read_shot(const Chunk& chunk, std::string name)
{
	ByteReader reader(chunk.data);
	SecondMap::Shot shot{.name = std::move(name), .followed_unit = {}, .offset = {}, .points = {}, .targets = {}, .times = {}};
	// what the editor shows as its length
	reader.read_f32();
	if (reader.read_u8() != 0)
	{
		shot.followed_unit = read_text(reader);
		shot.offset = read_floats<3>(reader);
	}
	const uint32_t point_count = reader.read_u32();
	check_count(reader, point_count, 17);
	for (uint32_t i = 0; i < point_count; i++)
	{
		const std::array<float, 3> position = read_floats<3>(reader);
		shot.points.push_back({.position = position, .progress = reader.read_f32()});
		reader.read_u8();
	}
	reader.read_u8();
	const uint32_t target_count = reader.read_u32();
	check_count(reader, target_count, 20);
	for (uint32_t i = 0; i < target_count; i++)
	{
		const float progress = reader.read_f32();
		const uint32_t kind = reader.read_u32();
		if (kind < uint32_t(SecondMap::Shot::TargetKind::Direction) || kind > uint32_t(SecondMap::Shot::TargetKind::Area)) throw FormatError("The map has a camera that looks at something unknown");
		SecondMap::Shot::Target target{.progress = progress, .kind = SecondMap::Shot::TargetKind(kind), .position = read_floats<3>(reader), .name = {}};
		if (target.kind == SecondMap::Shot::TargetKind::Unit || target.kind == SecondMap::Shot::TargetKind::Area) target.name = read_text(reader);
		shot.targets.push_back(std::move(target));
	}
	reader.read_u8();
	const uint32_t time_count = reader.read_u32();
	check_count(reader, time_count, 9);
	for (uint32_t i = 0; i < time_count; i++)
	{
		const float progress = reader.read_f32();
		shot.times.push_back({.progress = progress, .seconds = reader.read_f32()});
		reader.read_u8();
	}
	return shot;
}

void read_cinematics(const Chunk& map_chunk, SecondMap& map)
{
	if (const Chunk* const shots = map_chunk.find("ShtT"))
	{
		std::vector<std::string> names = read_child_names(*shots);
		for (std::size_t i = 0; i < shots->children.size(); i++) map.shots.push_back(read_shot(shots->children[i], std::move(names[i])));
	}
	const Chunk* const cinematics = map_chunk.find("CinT");
	if (!cinematics) return;
	const std::vector<std::string> names = read_child_names(*cinematics);
	for (std::size_t i = 0; i < cinematics->children.size(); i++)
	{
		ByteReader reader(cinematics->children[i].data);
		SecondMap::Cinematic& cinematic = map.cinematics.emplace_back(names[i]);
		const uint32_t count = reader.read_u32();
		check_count(reader, count, sizeof(uint16_t));
		for (uint32_t j = 0; j < count; j++) cinematic.shots.push_back(read_text(reader));
	}
}

void read_groups(const Chunk& chunk, SecondMap& map)
{
	const std::vector<std::string> names = read_child_names(chunk);
	for (std::size_t i = 0; i < chunk.children.size(); i++)
	{
		ByteReader reader(chunk.children[i].data);
		SecondMap::Group& group = map.groups.emplace_back(names[i]);
		const uint32_t count = reader.read_u32();
		check_count(reader, count, 8);
		for (uint32_t j = 0; j < count; j++)
		{
			group.units.push_back(reader.read_u32());
			// the same again
			reader.read_u32();
		}
	}
}

void read_diplomacy(const Chunk& chunk, SecondMap& map)
{
	ByteReader reader(chunk.data);
	map.diplomacy.resize(SecondMap::player_limit);
	for (std::array<SecondMap::Diplomacy, SecondMap::player_limit>& row : map.diplomacy)
	{
		for (SecondMap::Diplomacy& state : row)
		{
			const uint32_t value = reader.read_u32();
			if (value > uint32_t(SecondMap::Diplomacy::Allied)) throw FormatError("The map has players in an unknown relation");
			state = SecondMap::Diplomacy(value);
			// when it ends
			reader.read_u32();
		}
	}
}

void read_scenario(const Chunk& map_chunk, SecondMap& map)
{
	// how a library is called if there is none
	constexpr std::string_view no_script = "NULL";
	ByteReader reader(map_chunk.get("EtyM").data);
	map.script = read_text(reader);
	if (map.script == no_script) map.script.clear();
	for (const Chunk& chunk : map_chunk.get("Wrld").children)
	{
		if (chunk.name == "Plyr") map.players.push_back(read_player(chunk));
	}
	if (const Chunk* const areas = map_chunk.find("ArLs")) read_areas(*areas, map);
	if (const Chunk* const groups = map_chunk.find("GpNm")) read_groups(*groups, map);
	if (const Chunk* const diplomacy = map_chunk.find("DipM")) read_diplomacy(*diplomacy, map);
	read_cinematics(map_chunk, map);
	map.unit_names = read_names(map_chunk, "UtNm");
	map.unit_titles = read_names(map_chunk, "UDpT");
	map.territory_names = read_names(map_chunk, "TNmT");
}

Chunk read_chunk_file(std::span<const std::byte> data)
{
	const std::string start = to_utf8(data.first(std::min(data.size(), magic.size())));
	if (start != magic || data.size() < first_chunk_offset) throw FormatError("The file is not a map of Empire Earth II");
	Chunk file{};
	file.children = read_chunks(data, first_chunk_offset, 0, file.gaps);
	return file;
}

SecondMap read_map(std::span<const std::byte> data, bool is_scenario)
{
	const Chunk file = read_chunk_file(data);
	const Chunk& map_chunk = file.get("Wrld");
	SecondMap map;
	// the first one is the ground, the second one has the territories
	bool has_terrain = false;
	for (const Chunk& chunk : map_chunk.children)
	{
		if (chunk.name != "Terr") continue;
		if (std::exchange(has_terrain, true)) read_territories(chunk, map);
		else read_terrain(chunk, map);
	}
	if (!has_terrain) throw FormatError("The map has no ground");
	if (const Chunk* const positions = map_chunk.find("SPSL")) read_start_positions(*positions, map);
	// what is on it
	for (const Chunk& chunk : map_chunk.get("Wrld").children)
	{
		if (chunk.name == "Plyr")
		{
			if (ByteReader(chunk.data).read_u32() > max_player_count) throw FormatError("The map has too many players");
		}
		else if (chunk.name == "Unit") map.units.push_back(read_unit(chunk, map));
		else if (chunk.name == "UtFt") read_trees(chunk, map);
	}
	if (is_scenario) read_scenario(map_chunk, map);
	return map;
}
} // namespace

SecondMap read_second_map(std::span<const std::byte> data)
{
	return read_map(data, false);
}

SecondMap read_third_map(std::span<const std::byte> data, std::span<const std::byte> ground)
{
	SecondMap map;
	const Chunk ground_file = read_chunk_file(ground);
	read_third_terrain(ground_file.get("SMap").get("Terr"), map);
	const Chunk file = read_chunk_file(data);
	const Chunk& map_chunk = file.get("Wrld");
	if (const Chunk* const territories = map_chunk.find("Terr")) read_territories(*territories, map);
	if (const Chunk* const sites = map_chunk.find("SPMg")) read_sites(*sites, map);
	for (const Chunk& chunk : map_chunk.get("Wrld").children)
	{
		if (chunk.name == "Unit") map.units.push_back(read_unit(chunk, map));
		else if (chunk.name == "UtFt") read_third_trees(chunk, map);
	}
	return map;
}

SecondMap read_second_map_file(const std::filesystem::path& path)
{
	std::ifstream file(path, std::ios::binary);
	const std::string data{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
	if (!file) throw std::runtime_error(std::format("Failed to read {}", path.string()));
	if (!data.starts_with(zip_magic)) return read_second_map(std::as_bytes(std::span(data)));
	const ZipArchive archive(path);
	std::optional<std::vector<std::byte>> content;
	std::optional<std::vector<std::byte>> ground;
	for (const ZipArchive::Entry& entry : archive.get_entries())
	{
		if (entry.name.ends_with(".data")) content = archive.read(entry);
		if (entry.name.ends_with(".map")) ground = archive.read(entry);
	}
	if (!content || !ground) throw FormatError("The map lacks one of its two files");
	return read_third_map(*content, *ground);
}

SecondMap read_second_scenario(std::span<const std::byte> data)
{
	return read_map(data, true);
}
} // namespace formats
