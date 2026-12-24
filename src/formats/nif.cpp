#include "formats/nif.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <functional>
#include <map>
#include <string_view>

#include "formats/block_compression.hpp"
#include "formats/byte_reader.hpp"
#include "formats/error.hpp"

namespace formats
{
namespace
{
constexpr uint32_t version_10_0_1 = 0x0a000100;
constexpr uint32_t version_10_1 = 0x0a010000;
constexpr uint32_t version_10_2 = 0x0a020000;
// of the third game: texts are in a table, and blocks tell their size, except in the oldest of them
constexpr uint32_t version_20_0_4 = 0x14000004;
constexpr uint32_t version_20_2_7 = 0x14020007;
constexpr uint32_t version_20_2_8 = 0x14020008;
constexpr std::size_t max_version_text_byte_size = 64;
constexpr uint32_t max_texture_size = 4096;
// of a texture's patch, and what ends a mip level there
constexpr uint32_t patch_format = 2;
constexpr uint32_t patch_level_end = 0xffffffff;
constexpr uint16_t hidden_flag = 1;
constexpr uint16_t blended_flag = 1;
constexpr uint16_t tested_flag = 1 << 9;
// which of a node's textures is which
constexpr uint32_t base_texture_slot = 0;
constexpr uint32_t bump_texture_slot = 5;
// only in the third game
constexpr uint32_t parallax_texture_slot = 7;
// curves become straight lines between points that are this far apart
constexpr float curve_step = 1.0f / 30.0f;
constexpr uint32_t max_steps_per_key = 60;
constexpr float max_spline_seconds = 600.0f;
// a value that isn't set, and the place of points that don't exist
constexpr float unset_value = -3.0e38f;
constexpr uint32_t no_points = 0xffff;

// of values that change over time
enum class Interpolation : uint32_t
{
	Linear = 1,
	Quadratic = 2,
	// tension, bias and continuity
	Tbc = 3,
	// a rotation around each of the axes
	Axes = 4,
	Constant = 5
};

struct StoredImage
{
	struct Level
	{
		uint32_t width;
		uint32_t height;
		uint32_t offset;
	};

	uint32_t format = 0;
	uint32_t bit_count = 0;
	uint32_t pixel_byte_size = 0;
	// which byte of a pixel has which color
	std::array<std::size_t, 4> channels{0, 1, 2, 3};
	std::vector<Level> levels;
	std::vector<std::byte> bytes;
};

// What can be in a file. Every kind of block only uses some of it.
struct Block
{
	std::string_view type;
	std::string name;
	NifTransform transform;
	uint16_t flags = 0;
	// other blocks; negative if there is none
	std::vector<int32_t> extra_data;
	std::vector<int32_t> properties;
	std::vector<int32_t> children;
	std::vector<int32_t> bones;
	int32_t data = -1;
	int32_t skin = -1;
	std::string text;
	NifMesh mesh;
	NifTrack track;
	struct ControlledNode
	{
		std::string name;
		int32_t controller;
		// the block with all names in one text, and where it starts there
		int32_t palette = -1;
		uint32_t place = 0;
	};
	std::vector<ControlledNode> controlled_nodes;
	std::vector<NifAnimation::Event> events;
	StoredImage image;
	// from when to when it goes
	float start = 0.0f;
	float end = 0.0f;
	// a curve through points that another block has, which are stored as numbers around the middle of a range
	struct Curve
	{
		uint32_t first = no_points;
		float middle = 0.0f;
		float half_range = 0.0f;
	};
	Curve translations;
	Curve rotations;
	Curve scales;
	int32_t point_count = -1;
	std::vector<int16_t> points;
	uint32_t count = 0;
};

class BlockReader
{
public:
	BlockReader(std::span<const std::byte> data, uint32_t version, std::span<const std::string> texts = {}) : reader(data), version(version), texts(texts) {}

	uint8_t read_u8() { return reader.read_u8(); }
	uint16_t read_u16() { return reader.read_u16(); }
	uint32_t read_u32() { return reader.read_u32(); }
	int32_t read_link() { return int32_t(reader.read_u32()); }
	float read_f32() { return reader.read_f32(); }
	float read_unchecked_f32() { return reader.read_unchecked_f32(); }
	bool read_bool() { return reader.read_u8() != 0; }
	std::string read_text()
	{
		if (version < version_20_2_7) return reader.read_unterminated_string();
		const int32_t index = read_link();
		if (index < 0) return {};
		if (std::size_t(index) >= texts.size()) throw FormatError(std::format("The model refers to text {} of {}", index, texts.size()));
		return texts[std::size_t(index)];
	}
	bool is_third_game() const { return version >= version_20_0_4; }
	std::span<const std::byte> read_bytes(std::size_t count) { return reader.read_bytes(count); }
	void skip(std::size_t count) { reader.read_bytes(count); }
	std::size_t get_remaining() const { return reader.get_remaining(); }
	uint32_t get_version() const { return version; }

	// a count of elements that take at least so many bytes each, so that no damaged one takes all memory
	uint32_t read_count(std::size_t element_byte_size) { return check_count(reader.read_u32(), element_byte_size); }
	uint32_t check_count(uint32_t count, std::size_t element_byte_size) const
	{
		if (count > reader.get_remaining() / element_byte_size) throw FormatError(std::format("The model has too little data for {} elements", count));
		return count;
	}

	template<std::size_t count>
	std::array<float, count> read_floats()
	{
		std::array<float, count> values;
		for (float& value : values) value = reader.read_f32();
		return values;
	}

	std::vector<int32_t> read_links()
	{
		std::vector<int32_t> links(read_count(sizeof(int32_t)));
		for (int32_t& link : links) link = read_link();
		return links;
	}

private:
	ByteReader reader;
	uint32_t version;
	std::span<const std::string> texts;
};

float evaluate_curve(float start, float start_tangent, float end, float end_tangent, float position)
{
	const float squared = position * position;
	const float cubed = squared * position;
	return start * (2.0f * cubed - 3.0f * squared + 1.0f) + end * (3.0f * squared - 2.0f * cubed) + start_tangent * (cubed - 2.0f * squared + position) + end_tangent * (cubed - squared);
}

// curves become many straight lines
template<std::size_t count>
std::vector<NifTrack::Key<std::array<float, count>>> read_keys(BlockReader& reader)
{
	using Value = std::array<float, count>;
	struct StoredKey
	{
		float time;
		Value value;
		Value incoming{};
		Value outgoing{};
	};
	std::vector<StoredKey> stored(reader.read_count((1 + count) * sizeof(float)));
	if (stored.empty()) return {};
	const Interpolation interpolation = Interpolation(reader.read_u32());
	for (StoredKey& key : stored)
	{
		key.time = reader.read_f32();
		key.value = reader.read_floats<count>();
		if (interpolation == Interpolation::Quadratic)
		{
			key.incoming = reader.read_floats<count>();
			key.outgoing = reader.read_floats<count>();
		}
		else if (interpolation == Interpolation::Tbc) reader.skip(3 * sizeof(float));
		else if (interpolation != Interpolation::Linear && interpolation != Interpolation::Constant) throw FormatError(std::format("The animation has the unknown kind of keys {}", uint32_t(interpolation)));
	}
	// some of the game's lasers mix them up
	std::ranges::stable_sort(stored, {}, &StoredKey::time);
	std::vector<NifTrack::Key<Value>> keys;
	for (std::size_t i = 0; i < stored.size(); i++)
	{
		const StoredKey& key = stored[i];
		keys.push_back({key.time, key.value});
		if (interpolation != Interpolation::Quadratic || i + 1 == stored.size()) continue;
		const StoredKey& next = stored[i + 1];
		const uint32_t step_count = uint32_t(std::lround(std::clamp((next.time - key.time) / curve_step, 1.0f, float(max_steps_per_key))));
		for (uint32_t step = 1; step < step_count; step++)
		{
			const float position = float(step) / float(step_count);
			Value value;
			for (std::size_t j = 0; j < count; j++) value[j] = evaluate_curve(key.value[j], key.outgoing[j], next.value[j], next.incoming[j], position);
			keys.push_back({std::lerp(key.time, next.time, position), value});
		}
	}
	return keys;
}

float evaluate(const std::vector<NifTrack::Key<std::array<float, 1>>>& keys, float time)
{
	if (keys.empty()) return 0.0f;
	const auto next = std::ranges::upper_bound(keys, time, {}, &NifTrack::Key<std::array<float, 1>>::time);
	if (next == keys.begin()) return keys.front().value[0];
	const auto& previous = *(next - 1);
	if (next == keys.end()) return previous.value[0];
	return std::lerp(previous.value[0], next->value[0], (time - previous.time) / (next->time - previous.time));
}

// around x first, then y, then z
NifQuaternion make_rotation(float x, float y, float z)
{
	const float cx = std::cos(x / 2.0f), sx = std::sin(x / 2.0f);
	const float cy = std::cos(y / 2.0f), sy = std::sin(y / 2.0f);
	const float cz = std::cos(z / 2.0f), sz = std::sin(z / 2.0f);
	return {cx * cy * cz + sx * sy * sz, sx * cy * cz - cx * sy * sz, cx * sy * cz + sx * cy * sz, cx * cy * sz - sx * sy * cz};
}

std::vector<NifTrack::Key<NifQuaternion>> read_rotations(BlockReader& reader)
{
	std::vector<NifTrack::Key<NifQuaternion>> keys;
	const uint32_t count = reader.read_u32();
	if (count == 0) return keys;
	const Interpolation interpolation = Interpolation(reader.read_u32());
	if (interpolation == Interpolation::Axes)
	{
		if (!reader.is_third_game()) reader.skip(sizeof(float));
		std::array<std::vector<NifTrack::Key<std::array<float, 1>>>, 3> axes;
		std::vector<float> times;
		for (auto& axis : axes)
		{
			axis = read_keys<1>(reader);
			for (const auto& key : axis) times.push_back(key.time);
		}
		std::ranges::sort(times);
		times.erase(std::ranges::unique(times).begin(), times.end());
		for (const float time : times) keys.push_back({time, make_rotation(evaluate(axes[0], time), evaluate(axes[1], time), evaluate(axes[2], time))});
		return keys;
	}
	if (interpolation != Interpolation::Linear && interpolation != Interpolation::Quadratic && interpolation != Interpolation::Tbc && interpolation != Interpolation::Constant) throw FormatError(std::format("The animation has the unknown kind of rotations {}", uint32_t(interpolation)));
	reader.check_count(count, 5 * sizeof(float));
	for (uint32_t i = 0; i < count; i++)
	{
		const float time = reader.read_f32();
		if (!keys.empty() && time < keys.back().time) throw FormatError("The animation's rotations aren't in order");
		keys.push_back({time, reader.read_floats<4>()});
		if (interpolation == Interpolation::Tbc) reader.skip(3 * sizeof(float));
	}
	return keys;
}

NifTransform read_transform(BlockReader& reader, bool starts_with_rotation)
{
	NifTransform transform;
	if (starts_with_rotation) transform.rotation = reader.read_floats<9>();
	// two of the third game's models have undefined ones
	for (float& value : transform.translation)
	{
		value = reader.read_unchecked_f32();
		if (!std::isfinite(value)) value = 0.0f;
	}
	if (!starts_with_rotation) transform.rotation = reader.read_floats<9>();
	transform.scale = reader.read_f32();
	return transform;
}

void read_named(BlockReader& reader, Block& block)
{
	block.name = reader.read_text();
	block.extra_data = reader.read_links();
	// what changes it over time
	reader.read_link();
}

void read_placed(BlockReader& reader, Block& block)
{
	read_named(reader, block);
	block.flags = reader.read_u16();
	block.transform = read_transform(reader, false);
	block.properties = reader.read_links();
	// for collisions
	reader.read_link();
}

void read_node(BlockReader& reader, Block& block)
{
	read_placed(reader, block);
	block.children = reader.read_links();
	// lights
	reader.read_links();
}

void read_geometry(BlockReader& reader, Block& block)
{
	read_placed(reader, block);
	block.data = reader.read_link();
	block.skin = reader.read_link();
	if (reader.is_third_game())
	{
		// its shaders, which one is used, and whether that has changed
		reader.skip(std::size_t(reader.read_count(2 * sizeof(uint32_t))) * 2 * sizeof(uint32_t));
		reader.skip(5);
		return;
	}
	if (reader.read_bool())
	{
		// a shader
		reader.read_text();
		reader.read_u32();
	}
	if (reader.get_version() >= version_10_2) reader.read_u32();
}

// returns the number of vertices
uint32_t read_vertices(BlockReader& reader, NifMesh& mesh)
{
	// its group
	if (reader.is_third_game()) reader.read_u32();
	const uint32_t count = reader.read_u16();
	// what of it is kept in memory
	reader.skip(2);
	const auto read_vectors = [&]
	{
		std::vector<NifVector> vectors(reader.check_count(count, sizeof(NifVector)));
		for (NifVector& vector : vectors) vector = reader.read_floats<3>();
		return vectors;
	};
	if (reader.read_bool()) mesh.positions = read_vectors();
	const uint32_t flags = reader.read_u16();
	const uint32_t texture_coordinate_count = flags & 0x3f;
	if (reader.read_bool())
	{
		mesh.normals = read_vectors();
		// tangents of both directions
		if ((flags & 0xf000) != 0) reader.skip(std::size_t(count) * 2 * sizeof(NifVector));
	}
	// the sphere around it
	reader.skip(4 * sizeof(float));
	// colors
	if (reader.read_bool()) reader.skip(std::size_t(count) * 4 * sizeof(float));
	for (uint32_t i = 0; i < texture_coordinate_count; i++)
	{
		if (i > 0)
		{
			reader.skip(std::size_t(count) * 2 * sizeof(float));
			continue;
		}
		mesh.texture_coordinates.resize(reader.check_count(count, 2 * sizeof(float)));
		// a few of the game's models have undefined ones
		for (std::array<float, 2>& coordinates : mesh.texture_coordinates)
		{
			for (float& coordinate : coordinates) coordinate = reader.read_unchecked_f32();
		}
	}
	// whether it may change
	reader.skip(2);
	// more data for shaders
	if (reader.is_third_game()) reader.read_link();
	mesh.normals.resize(mesh.positions.size());
	mesh.texture_coordinates.resize(mesh.positions.size());
	return count;
}

uint32_t read_index(BlockReader& reader, const NifMesh& mesh)
{
	const uint32_t index = reader.read_u16();
	if (index >= mesh.positions.size()) throw FormatError(std::format("The model has a triangle with vertex {} of {}", index, mesh.positions.size()));
	return index;
}

void read_triangles(BlockReader& reader, Block& block)
{
	read_vertices(reader, block.mesh);
	const uint32_t triangle_count = reader.read_u16();
	reader.read_u32();
	if (reader.read_bool())
	{
		block.mesh.indices.resize(std::size_t(reader.check_count(triangle_count, 3 * sizeof(uint16_t))) * 3);
		for (uint32_t& index : block.mesh.indices) index = read_index(reader, block.mesh);
	}
	// which vertices are at the same place
	const uint32_t group_count = reader.read_u16();
	for (uint32_t i = 0; i < group_count; i++) reader.skip(reader.read_u16() * sizeof(uint16_t));
}

void read_strips(BlockReader& reader, Block& block)
{
	read_vertices(reader, block.mesh);
	reader.read_u16();
	std::vector<uint16_t> lengths(reader.read_u16());
	for (uint16_t& length : lengths) length = reader.read_u16();
	if (!reader.read_bool()) return;
	for (const uint16_t length : lengths)
	{
		std::vector<uint32_t> strip(reader.check_count(length, sizeof(uint16_t)));
		for (uint32_t& index : strip) index = read_index(reader, block.mesh);
		for (std::size_t i = 0; i + 2 < strip.size(); i++)
		{
			// every other triangle turns the other way
			const std::array<uint32_t, 3> triangle{strip[i + i % 2], strip[i + 1 - i % 2], strip[i + 2]};
			if (triangle[0] == triangle[1] || triangle[1] == triangle[2] || triangle[0] == triangle[2]) continue;
			block.mesh.indices.insert(block.mesh.indices.end(), triangle.begin(), triangle.end());
		}
	}
}

void read_skin_data(BlockReader& reader, Block& block)
{
	// of the whole skin, which the transforms of the bones already contain
	read_transform(reader, true);
	const uint32_t bone_count = reader.read_count(13 * sizeof(float));
	if (!reader.is_third_game()) reader.read_link();
	const bool has_weights = reader.read_bool();
	for (uint32_t i = 0; i < bone_count; i++)
	{
		NifMesh::Bone& bone = block.mesh.bones.emplace_back();
		bone.transform = read_transform(reader, true);
		// the sphere around what it moves
		reader.skip(4 * sizeof(float));
		const uint32_t weight_count = reader.read_u16();
		if (!has_weights) continue;
		bone.weights.resize(reader.check_count(weight_count, sizeof(uint16_t) + sizeof(float)));
		for (NifMesh::Weight& weight : bone.weights)
		{
			weight.vertex = reader.read_u16();
			weight.weight = reader.read_f32();
		}
	}
}

void skip_skin_partition(BlockReader& reader, Block&)
{
	const uint32_t partition_count = reader.read_count(10);
	for (uint32_t i = 0; i < partition_count; i++)
	{
		const std::size_t vertex_count = reader.read_u16();
		const std::size_t triangle_count = reader.read_u16();
		const std::size_t bone_count = reader.read_u16();
		const std::size_t strip_count = reader.read_u16();
		const std::size_t weight_count = reader.read_u16();
		reader.skip(bone_count * sizeof(uint16_t));
		if (reader.read_bool()) reader.skip(vertex_count * sizeof(uint16_t));
		if (reader.read_bool()) reader.skip(vertex_count * weight_count * sizeof(float));
		std::size_t index_count = strip_count == 0 ? triangle_count * 3 : 0;
		for (std::size_t j = 0; j < strip_count; j++) index_count += reader.read_u16();
		if (reader.read_bool()) reader.skip(index_count * sizeof(uint16_t));
		if (reader.read_bool()) reader.skip(vertex_count * weight_count);
	}
}

// returns the block with the image
int32_t read_texture_use(BlockReader& reader)
{
	const int32_t source = reader.read_link();
	// how it is repeated and filtered, and which coordinates it uses
	reader.skip(reader.is_third_game() ? 2 : 16);
	// how it moves
	if (reader.read_bool()) reader.skip(32);
	return source;
}

void read_texturing(BlockReader& reader, Block& block)
{
	read_named(reader, block);
	// how it is mixed with the colors
	reader.skip(reader.is_third_game() ? 2 : 4);
	const uint32_t slot_count = reader.read_count(1);
	for (uint32_t slot = 0; slot < slot_count; slot++)
	{
		if (!reader.read_bool()) continue;
		const int32_t source = read_texture_use(reader);
		if (slot == base_texture_slot) block.data = source;
		if (slot == bump_texture_slot) reader.skip(6 * sizeof(float));
		if (slot == parallax_texture_slot && reader.is_third_game()) reader.skip(sizeof(float));
	}
	const uint32_t shader_texture_count = reader.read_count(1);
	for (uint32_t i = 0; i < shader_texture_count; i++)
	{
		if (!reader.read_bool()) continue;
		read_texture_use(reader);
		reader.read_u32();
	}
}

void read_texture_source(BlockReader& reader, Block& block)
{
	read_named(reader, block);
	// whether it is a file of its own
	reader.read_bool();
	block.text = reader.read_text();
	block.data = reader.read_link();
	// what it should become in memory
	reader.skip(reader.is_third_game() ? 15 : 13);
}

void read_pixels(BlockReader& reader, Block& block)
{
	StoredImage& image = block.image;
	image.format = reader.read_u32();
	if (reader.is_third_game())
	{
		image.bit_count = reader.read_u8();
		// for the graphics card
		reader.skip(13);
		for (std::size_t i = 0; i < image.channels.size(); i++)
		{
			// what is in it and how, then how many bits it has
			const uint32_t channel = reader.read_u32();
			reader.skip(6);
			if (image.format <= 1 && channel < image.channels.size()) image.channels[channel] = i;
		}
		// the colors of a palette
		reader.read_link();
	}
	else
	{
		// which bits are which color
		reader.skip(16);
		image.bit_count = reader.read_u32();
		reader.skip(16);
	}
	const uint32_t level_count = reader.read_count(3 * sizeof(uint32_t));
	image.pixel_byte_size = reader.read_u32();
	for (uint32_t i = 0; i < level_count; i++)
	{
		StoredImage::Level level{};
		level.width = reader.read_u32();
		level.height = reader.read_u32();
		level.offset = reader.read_u32();
		image.levels.push_back(level);
	}
	const uint32_t byte_size = reader.read_u32();
	const uint32_t face_count = reader.is_third_game() ? reader.read_u32() : 1;
	if (face_count == 0 || face_count > 6) throw FormatError(std::format("The texture has {} faces", face_count));
	const std::span<const std::byte> bytes = reader.read_bytes(std::size_t(byte_size) * face_count);
	image.bytes.assign(bytes.begin(), bytes.end());
}

std::optional<BlockCompression> get_compression(const StoredImage& image)
{
	if (image.format == 4) return BlockCompression::Dxt1;
	if (image.format == 5) return BlockCompression::Dxt3;
	if (image.format == 6) return BlockCompression::Dxt5;
	return std::nullopt;
}

PixelImage unpack_level(const StoredImage& image, const StoredImage::Level& level)
{
	if (level.width == 0 || level.height == 0 || level.width > max_texture_size || level.height > max_texture_size) throw FormatError(std::format("The texture has an invalid size of {}x{}", level.width, level.height));
	if (level.offset > image.bytes.size()) throw FormatError("The texture has an image that starts after its end");
	const std::span<const std::byte> stored = std::span(image.bytes).subspan(level.offset);
	if (const std::optional<BlockCompression> compression = get_compression(image)) return unpack_blocks(stored, level.width, level.height, *compression);
	const bool has_unused_byte = image.format == 0 && image.pixel_byte_size == 4;
	if (image.format > 1 || (image.pixel_byte_size != image.format + 3 && !has_unused_byte) || image.bit_count != image.pixel_byte_size * 8) throw FormatError(std::format("The texture has the unknown pixel format {}", image.format));
	const std::size_t pixel_count = std::size_t(level.width) * level.height;
	if (stored.size() / image.pixel_byte_size < pixel_count) throw FormatError("The texture has too few pixels");
	PixelImage pixels{.width = level.width, .height = level.height, .has_alpha = image.format == 1, .pixels = std::vector<std::byte>(pixel_count * 4, std::byte(0xff))};
	const std::size_t channel_count = image.format + 3;
	if (std::ranges::any_of(std::span(image.channels).first(channel_count), [&](std::size_t channel) { return channel >= image.pixel_byte_size; })) throw FormatError("The texture has channels that its pixels don't have");
	for (std::size_t i = 0; i < pixel_count; i++)
	{
		for (std::size_t channel = 0; channel < channel_count; channel++) pixels.pixels[i * 4 + channel] = stored[i * image.pixel_byte_size + image.channels[channel]];
	}
	return pixels;
}

// what all that changes something over time have in common
void read_controller(BlockReader& reader)
{
	reader.skip(26);
}

void read_keyframe_controller(BlockReader& reader, Block& block)
{
	read_controller(reader);
	block.data = reader.read_link();
}

void read_keyframes(BlockReader& reader, Block& block)
{
	block.track.rotations = read_rotations(reader);
	block.track.translations = read_keys<3>(reader);
	for (const auto& key : read_keys<1>(reader)) block.track.scales.push_back({key.time, key.value[0]});
}

void read_sequence(BlockReader& reader, Block& block)
{
	block.name = reader.read_text();
	if (reader.is_third_game())
	{
		const bool has_palette = reader.get_version() < version_20_2_7;
		const uint32_t node_count = reader.read_count(7 * sizeof(uint32_t));
		reader.read_u32();
		for (uint32_t i = 0; i < node_count; i++)
		{
			const int32_t interpolator = reader.read_link();
			reader.read_link();
			if (has_palette)
			{
				const int32_t palette = reader.read_link();
				block.controlled_nodes.push_back({.name = {}, .controller = interpolator, .palette = palette, .place = reader.read_u32()});
			}
			else block.controlled_nodes.push_back({.name = reader.read_text(), .controller = interpolator});
			// what of the node it changes
			reader.skip(4 * sizeof(uint32_t));
		}
		reader.read_f32();
		block.data = reader.read_link();
		// whether it repeats, and how fast it is
		reader.skip(8);
		block.start = reader.read_f32();
		block.end = reader.read_f32();
		reader.read_link();
		reader.read_text();
		if (has_palette) reader.read_link();
		return;
	}
	// the node that the others are below
	reader.read_text();
	block.data = reader.read_link();
	const uint32_t count = reader.read_count(2 * sizeof(uint32_t));
	for (uint32_t i = 0; i < count; i++)
	{
		std::string name = reader.read_text();
		block.controlled_nodes.push_back({.name = std::move(name), .controller = reader.read_link()});
	}
}

void read_events(BlockReader& reader, Block& block)
{
	reader.read_text();
	const uint32_t count = reader.read_count(2 * sizeof(uint32_t));
	for (uint32_t i = 0; i < count; i++)
	{
		const float time = reader.read_f32();
		block.events.push_back({time, reader.read_text()});
	}
}

// where a node is as long as nothing else is known
void read_place(BlockReader& reader, Block& block)
{
	const NifVector translation = reader.read_floats<3>();
	const NifQuaternion rotation = reader.read_floats<4>();
	// not a number in a few files
	const float scale = reader.read_unchecked_f32();
	if (translation[0] > unset_value) block.track.translations.push_back({0.0f, translation});
	if (rotation[0] > unset_value) block.track.rotations.push_back({0.0f, rotation});
	if (scale > unset_value) block.track.scales.push_back({0.0f, scale});
}

void read_interpolator(BlockReader& reader, Block& block)
{
	read_place(reader, block);
	block.data = reader.read_link();
}

void read_spline_interpolator(BlockReader& reader, Block& block)
{
	block.start = reader.read_f32();
	block.end = reader.read_f32();
	block.data = reader.read_link();
	block.point_count = reader.read_link();
	read_place(reader, block);
	const std::array<Block::Curve*, 3> curves{&block.translations, &block.rotations, &block.scales};
	for (Block::Curve* const curve : curves) curve->first = reader.read_u32();
	for (Block::Curve* const curve : curves)
	{
		curve->middle = reader.read_f32();
		curve->half_range = reader.read_f32();
	}
}

void read_spline_points(BlockReader& reader, Block& block)
{
	// some aren't compressed, which no animation of the game uses
	reader.skip(std::size_t(reader.read_u32()) * sizeof(float));
	block.points.resize(reader.read_count(sizeof(int16_t)));
	for (int16_t& point : block.points) point = int16_t(reader.read_u16());
}

void skip_particle_system(BlockReader& reader, Block&)
{
	read_controller(reader);
	reader.skip(111);
	const uint32_t particle_count = reader.read_u16();
	reader.skip(2);
	reader.skip(std::size_t(particle_count) * 40);
	reader.skip(13);
}

void skip_particles(BlockReader& reader, Block& block)
{
	const std::size_t count = read_vertices(reader, block.mesh);
	if (reader.read_bool()) reader.skip(count * sizeof(float));
	reader.read_u16();
	if (reader.read_bool()) reader.skip(count * sizeof(float));
	if (reader.read_bool()) reader.skip(count * 4 * sizeof(float));
}

void skip_morph(BlockReader& reader, Block&)
{
	const uint32_t shape_count = reader.read_count(2 * sizeof(uint32_t));
	const std::size_t vertex_count = reader.read_u32();
	reader.read_u8();
	for (uint32_t i = 0; i < shape_count; i++)
	{
		const std::size_t key_count = reader.read_u32();
		const Interpolation interpolation = Interpolation(reader.read_u32());
		const std::size_t value_count = interpolation == Interpolation::Quadratic ? 4 : interpolation == Interpolation::Tbc ? 5 : 2;
		reader.skip(key_count * value_count * sizeof(float));
		reader.skip(vertex_count * sizeof(NifVector));
	}
}

using ReadBlock = std::function<void(BlockReader&, Block&)>;

// has a name and links, then a fixed number of bytes
ReadBlock skip_property(std::size_t byte_size)
{
	return [byte_size](BlockReader& reader, Block& block)
	{
		read_named(reader, block);
		reader.skip(byte_size);
	};
}

ReadBlock skip_bytes(std::size_t byte_size)
{
	return [byte_size](BlockReader& reader, Block&) { reader.skip(byte_size); };
}

ReadBlock skip_controller(std::size_t byte_size)
{
	return skip_bytes(26 + byte_size);
}

template<std::size_t count, std::size_t repetitions = 1>
void skip_keys(BlockReader& reader, Block&)
{
	for (std::size_t i = 0; i < repetitions; i++) read_keys<count>(reader);
}

// has a name, then a fixed number of bytes
ReadBlock skip_extra_data(std::size_t byte_size)
{
	return [byte_size](BlockReader& reader, Block&)
	{
		reader.read_text();
		reader.skip(byte_size);
	};
}

// Blocks of the second game don't tell how large they are, so nothing of it can be left out.
const std::map<std::string_view, ReadBlock>& get_block_readers()
{
	static const std::map<std::string_view, ReadBlock> readers{
		{"NiNode", read_node},
		{"NiBillboardNode", [](BlockReader& reader, Block& block)
			{
				read_node(reader, block);
				reader.read_u16();
			}},
		{"NiLODNode", [](BlockReader& reader, Block& block)
			{
				read_node(reader, block);
				reader.skip(10);
			}},
		{"NiRangeLODData", [](BlockReader& reader, Block&)
			{
				reader.skip(12);
				reader.skip(std::size_t(reader.read_u32()) * 8);
			}},
		{"NiTriShape", read_geometry},
		{"NiTriStrips", read_geometry},
		{"NiParticles", read_geometry},
		{"NiTriShapeData", read_triangles},
		{"NiTriStripsData", read_strips},
		{"NiParticlesData", skip_particles},
		{"NiSkinInstance", [](BlockReader& reader, Block& block)
			{
				block.data = reader.read_link();
				if (reader.is_third_game()) reader.read_link();
				reader.read_link();
				block.bones = reader.read_links();
			}},
		{"NiSkinData", read_skin_data},
		{"NiSkinPartition", skip_skin_partition},
		{"NiTexturingProperty", read_texturing},
		{"NiSourceTexture", read_texture_source},
		{"NiPixelData", read_pixels},
		{"NiAlphaProperty", [](BlockReader& reader, Block& block)
			{
				read_named(reader, block);
				block.flags = reader.read_u16();
				reader.read_u8();
			}},
		{"NiMaterialProperty", skip_property(56)},
		{"NiVertexColorProperty", skip_property(10)},
		{"NiZBufferProperty", skip_property(6)},
		{"NiSpecularProperty", skip_property(2)},
		{"NiStencilProperty", skip_property(29)},
		{"NiStringExtraData", [](BlockReader& reader, Block& block)
			{
				reader.read_text();
				block.text = reader.read_text();
			}},
		{"NiIntegerExtraData", skip_extra_data(4)},
		{"NiFloatExtraData", skip_extra_data(4)},
		{"NiBooleanExtraData", skip_extra_data(1)},
		{"NiTextKeyExtraData", read_events},
		{"NiControllerSequence", read_sequence},
		{"NiKeyframeController", read_keyframe_controller},
		{"NiKeyframeData", read_keyframes},
		{"NiTransformData", read_keyframes},
		{"NiStringPalette", [](BlockReader& reader, Block& block)
			{
				block.text = reader.read_text();
				reader.read_u32();
			}},
		{"NiTransformInterpolator", read_interpolator},
		{"NiBSplineCompTransformInterpolator", read_spline_interpolator},
		{"NiBSplineData", read_spline_points},
		{"NiBSplineBasisData", [](BlockReader& reader, Block& block) { block.count = reader.read_u32(); }},
		{"NiAlphaController", skip_controller(4)},
		{"NiVisController", skip_controller(4)},
		{"NiMaterialColorController", [](BlockReader& reader, Block&) { reader.skip(reader.get_version() >= version_10_1 ? 32 : 30); }},
		{"NiTextureTransformController", skip_controller(13)},
		{"NiUVController", skip_controller(6)},
		{"NiGeomMorpherController", [](BlockReader& reader, Block&) { reader.skip(reader.get_version() >= version_10_1 ? 33 : 31); }},
		{"NiFlipController", [](BlockReader& reader, Block&)
			{
				read_controller(reader);
				reader.skip(12);
				reader.read_links();
			}},
		{"NiMorphData", skip_morph},
		{"NiFloatData", skip_keys<1>},
		{"NiPosData", skip_keys<3>},
		{"NiColorData", skip_keys<4>},
		{"NiUVData", skip_keys<1, 4>},
		{"NiVisData", [](BlockReader& reader, Block&) { reader.skip(std::size_t(reader.read_u32()) * 5); }},
		{"NiDirectionalLight", [](BlockReader& reader, Block& block)
			{
				read_placed(reader, block);
				reader.read_links();
				reader.skip(40);
			}},
		{"NiParticleSystemController", skip_particle_system},
		{"NiParticleColorModifier", skip_bytes(12)},
		{"NiParticleGrowFade", skip_bytes(16)},
		{"NiParticleBomb", skip_bytes(56)},
		{"NiGravity", skip_bytes(44)}};
	return readers;
}

struct File
{
	std::vector<Block> blocks;
	std::vector<int32_t> roots;

	// nullptr if the link leads nowhere
	const Block* find(int32_t link) const
	{
		if (link < 0) return nullptr;
		if (std::size_t(link) >= blocks.size()) throw FormatError(std::format("The model refers to block {} of {}", link, blocks.size()));
		return &blocks[std::size_t(link)];
	}
	const Block* find(int32_t link, std::string_view type) const
	{
		const Block* const block = find(link);
		if (block && block->type != type) throw FormatError(std::format("The model has a {} where a {} should be", block->type, type));
		return block;
	}
};

// What the third game adds to the drawing isn't read.
bool is_needed(std::string_view type)
{
	static constexpr std::array<std::string_view, 22> types{"NiNode", "NiBillboardNode", "NiTriShape", "NiTriStrips", "NiTriShapeData", "NiTriStripsData", "NiSkinInstance", "NiSkinData", "NiTexturingProperty", "NiSourceTexture", "NiPixelData", "NiAlphaProperty", "NiStringExtraData",
		"NiTextKeyExtraData", "NiControllerSequence", "NiKeyframeData", "NiTransformData", "NiTransformInterpolator", "NiBSplineCompTransformInterpolator", "NiBSplineData", "NiBSplineBasisData", "NiStringPalette"};
	return std::ranges::contains(types, type);
}

// from the version on
File read_sized_blocks(std::span<const std::byte> data, uint32_t version)
{
	BlockReader reader(data, version_10_1);
	reader.read_u32();
	if (reader.read_u8() != 1) throw FormatError("The NIF file has its bytes in the other order");
	// of the studio's own format
	reader.read_u32();
	File file;
	file.blocks.resize(reader.read_count(sizeof(uint16_t) + sizeof(uint32_t)));
	std::vector<std::string_view> types;
	const uint32_t type_count = reader.read_u16();
	for (uint32_t i = 0; i < type_count; i++)
	{
		const std::string name = reader.read_text();
		const auto it = get_block_readers().find(name);
		types.push_back(it == get_block_readers().end() ? "" : it->first);
		if (version < version_20_2_7 && !is_needed(types.back())) throw FormatError(std::format("The NIF file has the unknown kind of block \"{}\"", name));
	}
	for (Block& block : file.blocks)
	{
		const uint32_t type = reader.read_u16() & 0x7fff;
		if (type >= types.size()) throw FormatError("The NIF file has a block of a kind that isn't listed");
		block.type = types[type];
	}
	if (version < version_20_2_7)
	{
		reader.skip(std::size_t(reader.read_u32()) * sizeof(uint32_t));
		BlockReader block_reader(reader.read_bytes(reader.get_remaining()), version);
		for (Block& block : file.blocks) get_block_readers().at(block.type)(block_reader, block);
		file.roots = block_reader.read_links();
		if (block_reader.get_remaining() != 0) throw FormatError(std::format("The NIF file is followed by {} unknown bytes", block_reader.get_remaining()));
		return file;
	}
	std::vector<uint32_t> byte_sizes(file.blocks.size());
	for (uint32_t& byte_size : byte_sizes) byte_size = reader.read_u32();
	std::vector<std::string> texts(reader.read_count(sizeof(uint32_t)));
	// the longest one
	reader.read_u32();
	for (std::string& text : texts) text = reader.read_text();
	reader.skip(std::size_t(reader.read_u32()) * sizeof(uint32_t));
	for (std::size_t i = 0; i < file.blocks.size(); i++)
	{
		const std::span<const std::byte> bytes = reader.read_bytes(byte_sizes[i]);
		Block& block = file.blocks[i];
		if (!is_needed(block.type)) continue;
		BlockReader block_reader(bytes, version, texts);
		get_block_readers().at(block.type)(block_reader, block);
		if (block_reader.get_remaining() != 0) throw FormatError(std::format("The NIF file has a {} that ends with {} unknown bytes", block.type, block_reader.get_remaining()));
	}
	file.roots = reader.read_links();
	if (reader.get_remaining() != 0) throw FormatError(std::format("The NIF file is followed by {} unknown bytes", reader.get_remaining()));
	return file;
}

File read_file(std::span<const std::byte> data)
{
	const std::span<const std::byte> start = data.first(std::min(data.size(), max_version_text_byte_size));
	const auto line_end = std::ranges::find(start, std::byte('\n'));
	const std::string version_text = to_utf8(start.first(std::size_t(line_end - start.begin())));
	if (line_end == start.end() || !version_text.contains("File Format, Version ")) throw FormatError("The data is not a NIF file");
	data = data.subspan(version_text.size() + 1);
	const uint32_t version = ByteReader(data).read_u32();
	if (version == version_20_0_4 || version == version_20_2_7 || version == version_20_2_8) return read_sized_blocks(data, version);
	if (version != version_10_0_1 && version != version_10_1 && version != version_10_2) throw FormatError(std::format("The NIF file has the unknown version {:#x}", version));

	BlockReader reader(data, version);
	reader.read_u32();
	// of the studio's own format
	if (version >= version_10_1) reader.read_u32();
	const uint32_t block_count = reader.read_count(sizeof(uint16_t));
	std::vector<std::string_view> types;
	const uint32_t type_count = reader.read_u16();
	for (uint32_t i = 0; i < type_count; i++)
	{
		const std::string name = reader.read_text();
		const auto it = get_block_readers().find(name);
		if (it == get_block_readers().end()) throw FormatError(std::format("The NIF file has the unknown kind of block \"{}\"", name));
		types.push_back(it->first);
	}
	File file;
	file.blocks.resize(block_count);
	for (Block& block : file.blocks)
	{
		const uint32_t type = reader.read_u16() & 0x7fff;
		if (type >= types.size()) throw FormatError("The NIF file has a block of a kind that isn't listed");
		block.type = types[type];
	}
	if (reader.read_u32() != 0) throw FormatError("The NIF file has groups of blocks, which aren't supported");
	for (Block& block : file.blocks)
	{
		// its group
		if (reader.read_u32() != 0) throw FormatError(std::format("The NIF file is damaged before a {}", block.type));
		get_block_readers().at(block.type)(reader, block);
	}
	file.roots = reader.read_links();
	if (reader.get_remaining() != 0) throw FormatError(std::format("The NIF file is followed by {} unknown bytes", reader.get_remaining()));
	return file;
}

class ModelBuilder
{
public:
	explicit ModelBuilder(const File& file) : file(file), node_indices(file.blocks.size()) {}

	NifModel build()
	{
		std::vector<Task> tasks;
		for (const int32_t root : file.roots) tasks.push_back(Task{.link = root, .parent = std::nullopt, .detail_level = 0, .texture = {}, .is_transparent = false});
		// not recursive, as damaged files could go down very far
		for (std::size_t i = 0; i < tasks.size(); i++) add(Task(tasks[i]), tasks);
		for (const Skin& skin : skins) add_bones(skin);
		return std::move(model);
	}

private:
	struct Task
	{
		int32_t link;
		std::optional<uint32_t> parent;
		uint32_t detail_level;
		// what the node inherits
		std::string texture;
		bool is_transparent;
	};
	struct Skin
	{
		uint32_t mesh;
		const Block* instance;
	};

	const File& file;
	NifModel model;
	std::vector<std::optional<uint32_t>> node_indices;
	std::vector<Skin> skins;

	void add(Task task, std::vector<Task>& tasks)
	{
		const Block* const block = file.find(task.link);
		if (!block) return;
		const bool is_group = block->type == "NiNode" || block->type == "NiBillboardNode" || block->type == "NiLODNode";
		const bool is_geometry = block->type == "NiTriShape" || block->type == "NiTriStrips";
		// lights and particles
		if (!is_group && !is_geometry) return;
		std::optional<uint32_t>& index = node_indices[std::size_t(task.link)];
		if (index) throw FormatError("The model has a node below several others");
		index = uint32_t(model.nodes.size());

		for (const int32_t link : block->properties)
		{
			const Block* const property = file.find(link);
			if (!property) continue;
			if (property->type == "NiTexturingProperty")
			{
				const Block* const source = file.find(property->data, "NiSourceTexture");
				task.texture = source ? source->text : "";
			}
			if (property->type == "NiAlphaProperty") task.is_transparent = (property->flags & (blended_flag | tested_flag)) != 0;
		}
		NifNode node{.name = block->name, .parent = task.parent, .transform = block->transform, .texture = task.texture};
		node.is_hidden = (block->flags & hidden_flag) != 0;
		node.is_transparent = task.is_transparent;
		node.is_billboard = block->type == "NiBillboardNode";
		node.detail_level = task.detail_level;
		for (const int32_t link : block->extra_data)
		{
			const Block* const extra_data = file.find(link);
			if (extra_data && extra_data->type == "NiStringExtraData") node.notes.push_back(extra_data->text);
		}
		if (is_geometry)
		{
			const Block* const data = file.find(block->data);
			if (data && !data->mesh.positions.empty())
			{
				node.mesh = uint32_t(model.meshes.size());
				if (const Block* const skin = file.find(block->skin, "NiSkinInstance")) skins.push_back(Skin{*node.mesh, skin});
				model.meshes.push_back(data->mesh);
			}
		}
		model.nodes.push_back(std::move(node));
		const bool has_levels = block->type == "NiLODNode";
		for (std::size_t i = 0; i < block->children.size(); i++)
		{
			tasks.push_back(Task{.link = block->children[i], .parent = index, .detail_level = has_levels ? uint32_t(i) : task.detail_level, .texture = task.texture, .is_transparent = task.is_transparent});
		}
	}

	void add_bones(const Skin& skin)
	{
		NifMesh& mesh = model.meshes[skin.mesh];
		const Block* const data = file.find(skin.instance->data, "NiSkinData");
		if (!data) throw FormatError("The model has a skin without data");
		if (data->mesh.bones.size() != skin.instance->bones.size()) throw FormatError("The model has a skin with an unexpected number of bones");
		for (std::size_t i = 0; i < data->mesh.bones.size(); i++)
		{
			NifMesh::Bone bone = data->mesh.bones[i];
			const int32_t link = skin.instance->bones[i];
			if (!file.find(link) || !node_indices[std::size_t(link)]) throw FormatError("The model has a skin with a bone that isn't one of its nodes");
			bone.node = *node_indices[std::size_t(link)];
			for (const NifMesh::Weight& weight : bone.weights)
			{
				if (weight.vertex >= mesh.positions.size()) throw FormatError("The model has a bone that moves a vertex that doesn't exist");
			}
			mesh.bones.push_back(std::move(bone));
		}
	}
};

// A curve of the third degree through its first and last point, whose others are evenly spread.
template<std::size_t count>
std::array<float, count> evaluate_spline(std::span<const int16_t> points, const Block::Curve& curve, uint32_t point_count, float position)
{
	constexpr int degree = 3;
	const int last_span = int(point_count) - degree - 1;
	const float place = std::clamp(position, 0.0f, 1.0f) * float(last_span + 1);
	const int span = std::min(int(place), last_span);
	const auto get_knot = [&](int i) { return float(std::clamp(i - degree, 0, last_span + 1)); };
	std::array<std::array<float, count>, degree + 1> values;
	for (int i = 0; i <= degree; i++)
	{
		for (std::size_t j = 0; j < count; j++) values[std::size_t(i)][j] = curve.middle + curve.half_range * float(points[std::size_t(span + i) * count + j]) / 32767.0f;
	}
	for (int step = 1; step <= degree; step++)
	{
		for (int i = degree; i >= step; i--)
		{
			const float start = get_knot(span + i);
			const float end = get_knot(span + i + degree + 1 - step);
			const float part = end > start ? (place - start) / (end - start) : 0.0f;
			for (std::size_t j = 0; j < count; j++) values[std::size_t(i)][j] = std::lerp(values[std::size_t(i) - 1][j], values[std::size_t(i)][j], part);
		}
	}
	return values[degree];
}

// becomes many straight lines
template<std::size_t count>
std::vector<NifTrack::Key<std::array<float, count>>> read_spline(const File& file, const Block& interpolator, const Block::Curve& curve)
{
	std::vector<NifTrack::Key<std::array<float, count>>> keys;
	const Block* const data = file.find(interpolator.data, "NiBSplineData");
	const Block* const basis = file.find(interpolator.point_count, "NiBSplineBasisData");
	if (curve.first == no_points || !data || !basis) return keys;
	if (basis->count < 4 || curve.first > data->points.size() || (data->points.size() - curve.first) / count < basis->count) throw FormatError("The animation has a curve with too few points");
	const float length = interpolator.end - interpolator.start;
	if (!(length >= 0.0f && length <= max_spline_seconds)) throw FormatError(std::format("The animation has a curve that takes {} seconds", length));
	const uint32_t step_count = std::max(uint32_t(std::lround(length / curve_step)), 1u);
	for (uint32_t step = 0; step <= step_count; step++)
	{
		const float position = float(step) / float(step_count);
		keys.push_back({interpolator.start + position * length, evaluate_spline<count>(std::span(data->points).subspan(curve.first), curve, basis->count, position)});
	}
	return keys;
}

// how a sequence of the third game moves a node; none if it changes something else
std::optional<NifTrack> make_track(const File& file, const Block* interpolator)
{
	if (!interpolator) return std::nullopt;
	NifTrack track = interpolator->track;
	if (interpolator->type == "NiTransformInterpolator")
	{
		const Block* const keyframes = file.find(interpolator->data);
		if (!keyframes) return track;
		if (!keyframes->track.rotations.empty()) track.rotations = keyframes->track.rotations;
		if (!keyframes->track.translations.empty()) track.translations = keyframes->track.translations;
		if (!keyframes->track.scales.empty()) track.scales = keyframes->track.scales;
		return track;
	}
	if (interpolator->type != "NiBSplineCompTransformInterpolator") return std::nullopt;
	if (auto keys = read_spline<3>(file, *interpolator, interpolator->translations); !keys.empty()) track.translations = std::move(keys);
	if (auto keys = read_spline<4>(file, *interpolator, interpolator->rotations); !keys.empty())
	{
		for (auto& [time, rotation] : keys)
		{
			const float length = std::sqrt(rotation[0] * rotation[0] + rotation[1] * rotation[1] + rotation[2] * rotation[2] + rotation[3] * rotation[3]);
			if (length < 1e-6f) rotation = {1.0f, 0.0f, 0.0f, 0.0f};
			else for (float& value : rotation) value /= length;
		}
		track.rotations = std::move(keys);
	}
	if (const auto keys = read_spline<1>(file, *interpolator, interpolator->scales); !keys.empty())
	{
		track.scales.clear();
		for (const auto& key : keys) track.scales.push_back({key.time, key.value[0]});
	}
	return track;
}

StoredImage read_image(std::span<const std::byte> data)
{
	File file = read_file(data);
	if (file.blocks.size() != 1 || file.blocks[0].type != "NiPixelData") throw FormatError("The NIF file isn't a texture");
	if (file.blocks[0].image.levels.empty()) throw FormatError("The texture has no images");
	return std::move(file.blocks[0].image);
}
} // namespace

NifModel read_nif_model(std::span<const std::byte> data)
{
	const File file = read_file(data);
	return ModelBuilder(file).build();
}

std::vector<NifAnimation> read_nif_animations(std::span<const std::byte> data)
{
	const File file = read_file(data);
	std::vector<NifAnimation> animations;
	for (const int32_t root : file.roots)
	{
		const Block* const sequence = file.find(root);
		if (!sequence || sequence->type != "NiControllerSequence") continue;
		NifAnimation& animation = animations.emplace_back();
		animation.name = sequence->name;
		if (const Block* const events = file.find(sequence->data, "NiTextKeyExtraData")) animation.events = events->events;
		for (const Block::ControlledNode& node : sequence->controlled_nodes)
		{
			const Block* const controller = file.find(node.controller);
			if (std::optional<NifTrack> moved = make_track(file, controller))
			{
				moved->node_name = node.name;
				if (const Block* const palette = file.find(node.palette, "NiStringPalette"))
				{
					if (node.place >= palette->text.size()) throw FormatError("The animation has a name that starts after the end of all names");
					// each ends with a zero
					moved->node_name = palette->text.substr(node.place, palette->text.find('\0', node.place) - node.place);
				}
				animation.tracks.push_back(std::move(*moved));
				continue;
			}
			// others change colors or hide something
			if (!controller || controller->type != "NiKeyframeController") continue;
			const Block* const keyframes = file.find(controller->data, "NiKeyframeData");
			if (!keyframes) continue;
			NifTrack& track = animation.tracks.emplace_back(keyframes->track);
			track.node_name = node.name;
			for (const auto& key : track.rotations) animation.end = std::max(animation.end, key.time);
			for (const auto& key : track.translations) animation.end = std::max(animation.end, key.time);
			for (const auto& key : track.scales) animation.end = std::max(animation.end, key.time);
		}
		if (sequence->end > sequence->start)
		{
			animation.start = sequence->start;
			animation.end = sequence->end;
		}
		for (const NifAnimation::Event& event : animation.events)
		{
			if (event.text == "start") animation.start = event.time;
			if (event.text == "end") animation.end = event.time;
		}
		animation.end = std::max(animation.start, animation.end);
	}
	return animations;
}

SstTexture read_nif_texture(std::span<const std::byte> data)
{
	const StoredImage image = read_image(data);
	SstTexture texture;
	for (const StoredImage::Level& level : image.levels) texture.levels.push_back({unpack_level(image, level)});
	return texture;
}

PixelImage read_patched_nif_texture(std::span<const std::byte> data, std::span<const std::byte> patch)
{
	StoredImage image = read_image(data);
	const std::optional<BlockCompression> compression = get_compression(image);
	if (!compression) throw FormatError("The texture can't have a patch");
	const std::size_t block_byte_size = get_block_byte_size(*compression);
	const StoredImage patch_image = read_image(patch);
	if (patch_image.format != patch_format) throw FormatError("The data is not a patch of a texture");
	ByteReader runs(patch_image.bytes);
	const uint32_t run_count = runs.read_u32();
	if (run_count > runs.get_remaining() / (2 * sizeof(uint32_t))) throw FormatError("The patch has too little data for its runs");
	ByteReader blocks(std::span(patch_image.bytes).subspan(sizeof(uint32_t) + std::size_t(run_count) * 2 * sizeof(uint32_t)));
	const StoredImage::Level& level = image.levels[0];
	if (level.offset > image.bytes.size()) throw FormatError("The texture has an image that starts after its end");
	const std::span<std::byte> target = std::span(image.bytes).subspan(level.offset);
	const std::size_t block_count = std::min(target.size() / block_byte_size, get_block_count(level.width, level.height));
	for (uint32_t i = 0; i < run_count; i++)
	{
		const uint32_t first = runs.read_u32();
		const uint32_t count = runs.read_u32();
		// what follows is for smaller mip levels
		if (first == patch_level_end) break;
		if (first > block_count || count > block_count - first) throw FormatError("The patch has blocks that the texture doesn't have");
		std::ranges::copy(blocks.read_bytes(count * block_byte_size), target.begin() + std::ptrdiff_t(first * block_byte_size));
	}
	return unpack_level(image, level);
}
} // namespace formats
