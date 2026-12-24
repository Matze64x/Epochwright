#include <cmath>
#include <cstdint>
#include <numbers>
#include <random>
#include <span>
#include <string_view>
#include <vector>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "formats/byte_writer.hpp"
#include "formats/error.hpp"
#include "formats/implode.hpp"
#include "formats/nif.hpp"

namespace
{
constexpr std::size_t none = 0xffffffff;
constexpr std::size_t version_10_1 = 0x0a010000;
constexpr std::size_t version_10_2 = 0x0a020000;
constexpr std::size_t version_20_2_8 = 0x14020008;

struct TestBlock
{
	std::string_view type;
	std::vector<std::byte> data;
};

void append_text(std::vector<std::byte>& data, std::string_view text)
{
	append_u32(data, text.size());
	append(data, to_bytes(text));
}

void append_links(std::vector<std::byte>& data, const std::vector<std::size_t>& links)
{
	append_u32(data, links.size());
	for (const std::size_t link : links) append_u32(data, link);
}

std::vector<std::byte> make_file(const std::vector<TestBlock>& blocks, std::size_t version = version_10_1)
{
	std::vector<std::byte> data = to_bytes("Gamebryo File Format, Version 10\n");
	append_u32(data, version);
	append_u32(data, 0);
	append_u32(data, blocks.size());
	append_u16(data, blocks.size());
	for (const TestBlock& block : blocks) append_text(data, block.type);
	for (std::size_t i = 0; i < blocks.size(); i++) append_u16(data, i);
	append_u32(data, 0);
	for (const TestBlock& block : blocks)
	{
		append_u32(data, 0);
		append(data, block.data);
	}
	append_links(data, {0});
	return data;
}

void append_named(std::vector<std::byte>& data, std::string_view name, const std::vector<std::size_t>& extra_data = {})
{
	append_text(data, name);
	append_links(data, extra_data);
	append_u32(data, none);
}

void append_placed(std::vector<std::byte>& data, std::string_view name, float x, const std::vector<std::size_t>& properties, const std::vector<std::size_t>& extra_data = {}, std::size_t flags = 0)
{
	append_named(data, name, extra_data);
	append_u16(data, flags);
	append_f32(data, {x, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 2.0f});
	append_links(data, properties);
	append_u32(data, none);
}

struct TestModel
{
	std::size_t version = version_10_1;
	std::size_t last_index = 2;
	std::size_t bone = 0;
	std::size_t weighted_vertex = 1;
	std::size_t child = 1;
};

// a node with a texture and a triangle below it, which the node moves as a bone
std::vector<std::byte> make_model(const TestModel& settings = {})
{
	std::vector<std::byte> node;
	append_placed(node, "root", 5.0f, {3}, {5});
	append_links(node, {settings.child, none});
	append_links(node, {});

	std::vector<std::byte> shape;
	append_placed(shape, "shape", 1.0f, {}, {}, 1);
	append_u32(shape, 2);
	append_u32(shape, 6);
	append_u8(shape, 0);
	if (settings.version == version_10_2) append_u32(shape, 0);

	std::vector<std::byte> triangles;
	append_u16(triangles, 3);
	append_u16(triangles, 0);
	append_u8(triangles, 1);
	append_f32(triangles, {0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f});
	append_u16(triangles, 1);
	append_u8(triangles, 0);
	append_f32(triangles, {0.0f, 0.0f, 0.0f, 1.0f});
	append_u8(triangles, 0);
	append_f32(triangles, {0.0f, 0.0f, 0.25f, 0.5f, INFINITY, 1.0f});
	append_u16(triangles, 0);
	append_u16(triangles, 1);
	append_u32(triangles, 3);
	append_u8(triangles, 1);
	for (const std::size_t index : {std::size_t(0), std::size_t(1), settings.last_index}) append_u16(triangles, index);
	append_u16(triangles, 1);
	append_u16(triangles, 2);
	append_u32(triangles, 0);

	std::vector<std::byte> texturing;
	append_named(texturing, "");
	append_u32(texturing, 2);
	append_u32(texturing, 1);
	append_u8(texturing, 1);
	append_u32(texturing, 4);
	for (int i = 0; i < 4; i++) append_u32(texturing, 0);
	append_u8(texturing, 0);
	append_u32(texturing, 0);

	std::vector<std::byte> source;
	append_named(source, "");
	append_u8(source, 1);
	append_text(source, "stone.tga");
	append_u32(source, none);
	for (int i = 0; i < 3; i++) append_u32(source, 0);
	append_u8(source, 1);

	std::vector<std::byte> note;
	append_text(note, "UserPropBuffer");
	append_text(note, "a note");

	std::vector<std::byte> skin;
	append_u32(skin, 7);
	append_u32(skin, 0);
	append_links(skin, {settings.bone});

	std::vector<std::byte> skin_data;
	for (int i = 0; i < 2; i++)
	{
		append_f32(skin_data, {1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, float(i) * 3.0f, 0.0f, 0.0f, 1.0f});
		if (i > 0) continue;
		append_u32(skin_data, 1);
		append_u32(skin_data, none);
		append_u8(skin_data, 1);
	}
	append_f32(skin_data, {0.0f, 0.0f, 0.0f, 1.0f});
	append_u16(skin_data, 1);
	append_u16(skin_data, settings.weighted_vertex);
	append_f32(skin_data, {0.75f});

	return make_file({{"NiNode", node}, {"NiTriShape", shape}, {"NiTriShapeData", triangles}, {"NiTexturingProperty", texturing}, {"NiSourceTexture", source}, {"NiStringExtraData", note}, {"NiSkinInstance", skin}, {"NiSkinData", skin_data}}, settings.version);
}

std::vector<std::byte> make_animation()
{
	std::vector<std::byte> sequence;
	append_text(sequence, "walk");
	append_text(sequence, "root");
	append_u32(sequence, 1);
	append_u32(sequence, 1);
	append_text(sequence, "leg");
	append_u32(sequence, 2);

	std::vector<std::byte> events;
	append_text(events, "");
	append_u32(events, 2);
	append_f32(events, {0.0f});
	append_text(events, "start");
	append_f32(events, {1.0f});
	append_text(events, "end");

	std::vector<std::byte> controller;
	append_u32(controller, none);
	append_u16(controller, 0);
	append_f32(controller, {1.0f, 0.0f, 0.0f, 1.0f});
	append_u32(controller, 0);
	append_u32(controller, 3);

	std::vector<std::byte> keyframes;
	// a rotation around each axis, of which only the last changes
	append_u32(keyframes, 1);
	append_u32(keyframes, 4);
	append_f32(keyframes, {0.0f});
	append_u32(keyframes, 0);
	append_u32(keyframes, 0);
	append_u32(keyframes, 2);
	append_u32(keyframes, 1);
	append_f32(keyframes, {0.0f, 0.0f, 1.0f, std::numbers::pi_v<float>});
	// a curve
	append_u32(keyframes, 2);
	append_u32(keyframes, 2);
	append_f32(keyframes, {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f});
	append_f32(keyframes, {1.0f, 8.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f});
	append_u32(keyframes, 0);
	return make_file({{"NiControllerSequence", sequence}, {"NiTextKeyExtraData", events}, {"NiKeyframeController", controller}, {"NiKeyframeData", keyframes}});
}

// replaces the first level's only block with a white one
std::vector<std::byte> make_patch(std::size_t block = 0)
{
	std::vector<std::byte> pixels;
	append_u32(pixels, 2);
	for (int i = 0; i < 9; i++) append_u32(pixels, 0);
	append_u32(pixels, 1);
	append_u32(pixels, 1);
	for (const std::size_t value : {36, 1, 0, 36}) append_u32(pixels, value);
	for (const std::size_t value : {std::size_t(3), block, std::size_t(1), none, std::size_t(0), none, std::size_t(0)}) append_u32(pixels, value);
	append_u32(pixels, 0xffffffff);
	append_u32(pixels, 0);
	return make_file({{"NiPixelData", pixels}});
}

std::vector<std::byte> make_texture()
{
	std::vector<std::byte> pixels;
	append_u32(pixels, 4);
	for (int i = 0; i < 9; i++) append_u32(pixels, 0);
	append_u32(pixels, 2);
	append_u32(pixels, 0);
	for (const std::size_t value : {4, 4, 0, 2, 2, 8}) append_u32(pixels, value);
	append_u32(pixels, 16);
	// red and black, then their mixture and nothing; the first row has one of each
	append_u16(pixels, 0x0000);
	append_u16(pixels, 0xf800);
	append_u32(pixels, 0b11100100);
	// blue and black with two mixtures
	append_u16(pixels, 0x001f);
	append_u16(pixels, 0x0000);
	append_u32(pixels, 0b1110);
	return make_file({{"NiPixelData", pixels}});
}
// the third game's way: texts are in a table, and every block has its size
std::vector<std::byte> make_sized_file(const std::vector<TestBlock>& blocks, const std::vector<std::string_view>& texts)
{
	std::vector<std::byte> data = to_bytes("Gamebryo File Format, Version 20\n");
	append_u32(data, version_20_2_8);
	append_u8(data, 1);
	append_u32(data, 0);
	append_u32(data, blocks.size());
	append_u16(data, blocks.size());
	for (const TestBlock& block : blocks) append_text(data, block.type);
	for (std::size_t i = 0; i < blocks.size(); i++) append_u16(data, i);
	for (const TestBlock& block : blocks) append_u32(data, block.data.size());
	append_u32(data, texts.size());
	append_u32(data, 100);
	for (const std::string_view text : texts) append_text(data, text);
	append_u32(data, 0);
	for (const TestBlock& block : blocks) append(data, block.data);
	append_links(data, {0});
	return data;
}

// a node with a block that isn't known
std::vector<std::byte> make_sized_model()
{
	std::vector<std::byte> node;
	append_u32(node, 1);
	append_links(node, {1});
	append_u32(node, none);
	append_u16(node, 0);
	append_f32(node, {NAN, 7.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 1.0f});
	append_links(node, {});
	append_u32(node, none);
	append_links(node, {});
	append_links(node, {});
	return make_sized_file({{"NiNode", node}, {"NiSomething", {std::byte(1), std::byte(2)}}}, {"other", "root"});
}

// a curve through four points, from 0 to 8
std::vector<std::byte> make_spline_animation(std::size_t point_count = 4)
{
	std::vector<std::byte> sequence;
	append_u32(sequence, 0);
	append_u32(sequence, 1);
	append_u32(sequence, 1);
	for (const std::size_t value : {std::size_t(1), none, std::size_t(1), none, std::size_t(0), none, none}) append_u32(sequence, value);
	append_f32(sequence, {1.0f});
	append_u32(sequence, none);
	append_u32(sequence, 0);
	append_f32(sequence, {1.0f, 0.0f, 1.0f});
	append_u32(sequence, none);
	append_u32(sequence, 1);

	std::vector<std::byte> interpolator;
	append_f32(interpolator, {0.0f, 1.0f});
	append_u32(interpolator, 2);
	append_u32(interpolator, 3);
	append_f32(interpolator, {-3.4e38f, -3.4e38f, -3.4e38f, 1.0f, 0.0f, 0.0f, 0.0f, -3.4e38f});
	for (const std::size_t first : {0, 0xffff, 0xffff}) append_u32(interpolator, first);
	append_f32(interpolator, {4.0f, 4.0f, 0.0f, 0.0f, 0.0f, 0.0f});

	std::vector<std::byte> points;
	append_u32(points, 0);
	append_u32(points, 12);
	for (const int point : {-32767, -32767, 32767, 32767})
	{
		for (int i = 0; i < 3; i++) append_u16(points, std::size_t(uint16_t(point)));
	}
	std::vector<std::byte> basis;
	append_u32(basis, point_count);
	return make_sized_file({{"NiControllerSequence", sequence}, {"NiBSplineCompTransformInterpolator", interpolator}, {"NiBSplineData", points}, {"NiBSplineBasisData", basis}}, {"walk", "leg"});
}
} // namespace

TEST_CASE("a NIF model of the third game skips what isn't known")
{
	const formats::NifModel model = formats::read_nif_model(make_sized_model());
	REQUIRE(model.nodes.size() == 1);
	CHECK(model.nodes[0].name == "root");
	CHECK(model.nodes[0].transform.translation == formats::NifVector{0.0f, 7.0f, 0.0f});
}

TEST_CASE("a NIF animation of the third game follows curves through stored points")
{
	const std::vector<formats::NifAnimation> animations = formats::read_nif_animations(make_spline_animation());
	REQUIRE(animations.size() == 1);
	CHECK(animations[0].name == "walk");
	CHECK(animations[0].end == 1.0f);
	REQUIRE(animations[0].tracks.size() == 1);
	const formats::NifTrack& track = animations[0].tracks[0];
	CHECK(track.node_name == "leg");
	REQUIRE(track.translations.size() == 31);
	CHECK(track.translations.front().value[1] == Catch::Approx(0.0f).margin(1e-5f));
	CHECK(track.translations[15].value[1] == Catch::Approx(4.0f));
	// 8 * (3 * t^2 - 2 * t^3)
	CHECK(track.translations[10].value[1] == Catch::Approx(8.0f * 7.0f / 27.0f));
	CHECK(track.translations.back().value[1] == Catch::Approx(8.0f));
	// it doesn't turn, but its rotation is known
	CHECK(track.rotations.size() == 1);
	CHECK(track.scales.empty());
	CHECK_THROWS_AS(formats::read_nif_animations(make_spline_animation(5)), formats::FormatError);
	CHECK_THROWS_AS(formats::read_nif_animations(make_spline_animation(3)), formats::FormatError);
}

TEST_CASE("a NIF model has nodes, meshes, textures and bones")
{
	for (const std::size_t version : {version_10_1, version_10_2})
	{
		const formats::NifModel model = formats::read_nif_model(make_model({.version = version}));
		REQUIRE(model.nodes.size() == 2);
		CHECK(model.nodes[0].name == "root");
		CHECK_FALSE(model.nodes[0].parent);
		CHECK(model.nodes[0].transform.translation[0] == 5.0f);
		CHECK(model.nodes[0].transform.scale == 2.0f);
		CHECK(model.nodes[0].notes == std::vector<std::string>{"a note"});
		CHECK_FALSE(model.nodes[0].is_hidden);
		CHECK(model.nodes[1].parent == 0u);
		CHECK(model.nodes[1].is_hidden);
		// from the node above
		CHECK(model.nodes[1].texture == "stone.tga");
		REQUIRE(model.nodes[1].mesh == 0u);
		REQUIRE(model.meshes.size() == 1);
		const formats::NifMesh& mesh = model.meshes[0];
		CHECK(mesh.positions.size() == 3);
		CHECK(mesh.normals.size() == 3);
		CHECK(mesh.texture_coordinates[1] == std::array{0.25f, 0.5f});
		// undefined in the file
		CHECK(mesh.texture_coordinates[2] == std::array{0.0f, 1.0f});
		CHECK(mesh.indices == std::vector<uint32_t>{0, 1, 2});
		REQUIRE(mesh.bones.size() == 1);
		CHECK(mesh.bones[0].node == 0);
		CHECK(mesh.bones[0].transform.translation[0] == 3.0f);
		REQUIRE(mesh.bones[0].weights.size() == 1);
		CHECK(mesh.bones[0].weights[0].vertex == 1);
		CHECK(mesh.bones[0].weights[0].weight == 0.75f);
	}
}

TEST_CASE("a NIF model rejects links to what doesn't exist")
{
	CHECK_THROWS_AS(formats::read_nif_model(make_model({.last_index = 3})), formats::FormatError);
	CHECK_THROWS_AS(formats::read_nif_model(make_model({.bone = 2})), formats::FormatError);
	CHECK_THROWS_AS(formats::read_nif_model(make_model({.bone = 100})), formats::FormatError);
	CHECK_THROWS_AS(formats::read_nif_model(make_model({.weighted_vertex = 3})), formats::FormatError);
	CHECK_THROWS_AS(formats::read_nif_model(make_model({.child = 100})), formats::FormatError);
	// a node below itself
	CHECK_THROWS_AS(formats::read_nif_model(make_model({.child = 0})), formats::FormatError);
	CHECK_THROWS_AS(formats::read_nif_model(make_model({.version = 0x14010003})), formats::FormatError);
	CHECK_THROWS_AS(formats::read_nif_model(make_file({{"NiSomething", {}}})), formats::FormatError);
	CHECK_THROWS_AS(formats::read_nif_model(to_bytes("something else")), formats::FormatError);
}

TEST_CASE("a NIF animation turns curves and rotations around axes into simple keys")
{
	const std::vector<formats::NifAnimation> animations = formats::read_nif_animations(make_animation());
	REQUIRE(animations.size() == 1);
	const formats::NifAnimation& animation = animations[0];
	CHECK(animation.name == "walk");
	CHECK(animation.start == 0.0f);
	CHECK(animation.end == 1.0f);
	CHECK(animation.events.size() == 2);
	REQUIRE(animation.tracks.size() == 1);
	const formats::NifTrack& track = animation.tracks[0];
	CHECK(track.node_name == "leg");
	REQUIRE(track.rotations.size() == 2);
	CHECK(track.rotations[0].value[0] == Catch::Approx(1.0f));
	// half a turn around z
	CHECK(std::abs(track.rotations[1].value[0]) < 1e-6f);
	CHECK(track.rotations[1].value[3] == Catch::Approx(1.0f));
	REQUIRE(track.translations.size() == 31);
	CHECK(track.translations[15].time == Catch::Approx(0.5f));
	CHECK(track.translations[15].value[0] == Catch::Approx(4.0f));
	// it starts slowly
	CHECK(track.translations[1].value[0] < 0.1f);
	CHECK(track.translations.back().value[0] == 8.0f);
	CHECK(track.scales.empty());
}

TEST_CASE("a NIF texture unpacks its blocks")
{
	const formats::SstTexture texture = formats::read_nif_texture(make_texture());
	REQUIRE(texture.levels.size() == 2);
	const formats::PixelImage& image = texture.levels[0].at(0);
	CHECK(image.width == 4);
	CHECK(image.has_alpha);
	const auto get_pixel = [](const formats::PixelImage& source, std::size_t index)
	{
		std::array<uint32_t, 4> pixel;
		for (std::size_t i = 0; i < 4; i++) pixel[i] = std::to_integer<uint32_t>(source.pixels[index * 4 + i]);
		return pixel;
	};
	CHECK(get_pixel(image, 0) == std::array<uint32_t, 4>{0, 0, 0, 255});
	CHECK(get_pixel(image, 1) == std::array<uint32_t, 4>{255, 0, 0, 255});
	CHECK(get_pixel(image, 2) == std::array<uint32_t, 4>{127, 0, 0, 255});
	CHECK(get_pixel(image, 3) == std::array<uint32_t, 4>{0, 0, 0, 0});
	const formats::PixelImage& small_image = texture.levels[1].at(0);
	CHECK(small_image.pixels.size() == 16);
	CHECK_FALSE(small_image.has_alpha);
	CHECK(get_pixel(small_image, 0) == std::array<uint32_t, 4>{0, 0, 170, 255});
	CHECK(get_pixel(small_image, 1) == std::array<uint32_t, 4>{0, 0, 85, 255});
	CHECK_THROWS_AS(formats::read_nif_texture(make_model()), formats::FormatError);

	const formats::PixelImage patched = formats::read_patched_nif_texture(make_texture(), make_patch());
	CHECK(patched.width == 4);
	CHECK(get_pixel(patched, 0) == std::array<uint32_t, 4>{255, 255, 255, 255});
	CHECK_THROWS_AS(formats::read_patched_nif_texture(make_texture(), make_patch(1)), formats::FormatError);
	CHECK_THROWS_AS(formats::read_patched_nif_texture(make_texture(), make_texture()), formats::FormatError);
}

// mostly for the sanitizers: whatever the damage, only a FormatError may come out
TEST_CASE("damaged NIF files are read or rejected, but nothing else happens")
{
	const auto check = [](std::span<const std::byte> data)
	{
		const auto attempt = [&](auto read)
		{
			try
			{
				read(data);
			}
			catch (const formats::FormatError&)
			{
			}
		};
		attempt(formats::read_nif_model);
		attempt(formats::read_nif_animations);
		attempt(formats::read_nif_texture);
		attempt([](std::span<const std::byte> patch) { formats::read_patched_nif_texture(make_texture(), patch); });
	};
	std::mt19937 random(1);
	for (const std::vector<std::byte>& valid : {make_model(), make_animation(), make_texture(), make_patch(), make_sized_model(), make_spline_animation()})
	{
		for (std::size_t size = 0; size < valid.size(); size++) CHECK_NOTHROW(check(std::span(valid).first(size)));
		for (int i = 0; i < 10000; i++)
		{
			std::vector<std::byte> damaged = valid;
			for (uint32_t j = 0; j <= random() % 3; j++) damaged[random() % damaged.size()] = std::byte(random() & 0xff);
			CHECK_NOTHROW(check(damaged));
		}
	}
}
