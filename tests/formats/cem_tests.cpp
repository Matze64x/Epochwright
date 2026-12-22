#include <cmath>
#include <cstdint>
#include <limits>
#include <random>
#include <span>
#include <string_view>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "formats/byte_writer.hpp"
#include "formats/cem.hpp"
#include "formats/error.hpp"
#include "formats/implode.hpp"

namespace
{
struct TestModel
{
	std::string_view name = "model";
	uint32_t part_count = 0;
	uint32_t last_index = 3;
	uint32_t material_triangle_count = 2;
	uint32_t material_vertex_count = 4;
	float radius = 1.5f;
};

// four vertices, two levels of detail with two triangles and one, a material, an attachment point and two frames
std::vector<std::byte> make_model(const TestModel& settings)
{
	std::vector<std::byte> data = to_bytes("SSMF");
	append_u16(data, 2);
	append_u16(data, 0);
	for (const uint32_t count : {2u, 4u, 1u, 1u, 2u, settings.part_count, 2u}) append_u32(data, count);
	append_string(data, settings.name);
	append_f32(data, {1.0f, 2.0f, 3.0f});
	append_u32(data, 2);
	for (const uint32_t index : {0u, 1u, 2u, 2u, 1u, settings.last_index}) append_u32(data, index);
	append_u32(data, 1);
	for (const uint32_t index : {0u, 1u, 3u}) append_u32(data, index);

	append_string(data, "player color");
	append_u32(data, 7);
	for (const uint32_t value : {0u, settings.material_triangle_count, 0u, 1u, 0u, settings.material_vertex_count}) append_u32(data, value);
	append_string(data, "texture");
	append_string(data, "attack");
	for (const float offset : {0.0f, 10.0f})
	{
		append_f32(data, {settings.radius});
		for (const float x : {0.0f, 1.0f, 2.0f, 3.0f}) append_f32(data, {offset + x, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.25f, 0.75f});
		append_f32(data, {offset, 5.0f, 6.0f});
		append_f32(data, {1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f});
		append_f32(data, {offset, 0.0f, 0.0f, offset + 3.0f, 0.0f, 0.0f});
	}
	return data;
}

struct OldTestModel
{
	uint32_t frame_count = 2;
	uint32_t part_count = 0;
	uint32_t last_corner = 3;
	uint32_t last_point = 2;
	uint32_t last_triangle = 1;
	uint32_t normal = 41 * 125 + 20;
};

// version 1.3: two triangles, of which the second has the player color, with four corners at three points
std::vector<std::byte> make_old_model(const OldTestModel& settings)
{
	std::vector<std::byte> data = to_bytes("SSMF");
	append_u16(data, 1);
	append_u16(data, 3);
	for (const uint32_t count : {settings.frame_count, 1u, 3u, 2u, 2u, 4u, 1u, settings.part_count}) append_u32(data, count);
	append_string(data, "old model");
	append_f32(data, {1.0f, 2.0f, 3.0f});
	append_u8(data, 0);
	for (const uint32_t point : {0u, 0u, 1u}) append_u32(data, point);
	// the first triangle's last corner has other texture coordinates in the second triangle
	float u = 0.0f;
	for (const uint32_t corner : {0u, 1u, 2u, 2u, 1u, settings.last_corner})
	{
		append_u32(data, corner);
		append_f32(data, {corner == 1 ? 0.5f : u, 0.75f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 0.0f, 0.0f});
		u += 1.0f;
	}
	append_string(data, "staff");
	for (const uint32_t value : {1u, 0u}) append_u32(data, value);
	append_string(data, "player color");
	for (const uint32_t value : {1u, 1u}) append_u32(data, value);
	for (const uint32_t value : {2u, 0u, settings.last_triangle}) append_u32(data, value);
	append_u8(data, 1);
	append_string(data, "texture");
	append_u32(data, 2);
	for (const uint32_t value : {0u, 0u, 1u, 0u, 2u, 0u, settings.last_point, 0u}) append_u32(data, value);
	append_string(data, "attack");
	for (uint32_t i = 0; i < settings.frame_count; i++)
	{
		const float offset = float(i) * 10.0f;
		append_f32(data, {1.5f});
		for (const float x : {0.0f, 1.0f, 2.0f}) append_f32(data, {offset + x, 0.0f, 0.0f});
		// the middles of the sides facing -x, -y and +z, then a corner of the cube
		for (const uint32_t normal : {41u * 120 + 20, 41u * 121 + 20, settings.normal}) append_u16(data, normal);
		append_u16(data, 41 * 6 * 41 - 1);
		append_f32(data, {offset, 5.0f, 6.0f});
		append_f32(data, {1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f});
		append_f32(data, {offset, 0.0f, 0.0f, offset + 2.0f, 0.0f, 0.0f});
	}
	return data;
}

void check_damaged(const std::vector<std::byte>& valid)
{
	for (std::size_t size = 0; size < valid.size(); size++) CHECK_THROWS_AS(formats::read_cem(std::span(valid).first(size)), formats::FormatError);

	std::mt19937 random(1);
	const auto read_damaged = [&]
	{
		std::vector<std::byte> damaged = valid;
		for (uint32_t i = 0; i <= random() % 3; i++) damaged[random() % damaged.size()] = std::byte(random() & 0xff);
		try
		{
			formats::read_cem(damaged);
		}
		catch (const formats::FormatError&)
		{
		}
	};
	for (int i = 0; i < 20000; i++) CHECK_NOTHROW(read_damaged());
}
} // namespace

TEST_CASE("a model has levels of detail, materials, frames and attachment points")
{
	const formats::CemModel model = formats::read_cem(make_model({}));
	CHECK(model.name == "model");
	CHECK(model.center == formats::CemVector{1.0f, 2.0f, 3.0f});
	REQUIRE(model.levels.size() == 2);
	CHECK(model.levels[0] == std::vector<uint32_t>{0, 1, 2, 2, 1, 3});
	CHECK(model.levels[1] == std::vector<uint32_t>{0, 1, 3});
	REQUIRE(model.materials.size() == 1);
	CHECK(model.materials[0].name == "player color");
	CHECK(model.materials[0].texture_index == 7);
	CHECK(model.materials[0].texture_name == "texture");
	CHECK(model.materials[0].ranges.at(1).count == 1);
	CHECK(model.attachment_point_names == std::vector<std::string>{"attack"});
	REQUIRE(model.frames.size() == 2);
	CHECK(model.frames[1].vertices.at(2).position == formats::CemVector{12.0f, 0.0f, 0.0f});
	CHECK(model.frames[1].vertices.at(2).texture_coordinates == std::array<float, 2>{0.25f, 0.75f});
	CHECK(model.frames[1].attachment_points.at(0) == formats::CemVector{10.0f, 5.0f, 6.0f});
	CHECK(model.frames[1].upper_bound == formats::CemVector{13.0f, 0.0f, 0.0f});
}

TEST_CASE("a model has nested parts")
{
	std::vector<std::byte> data = make_model({.part_count = 2});
	append(data, make_model({.name = "first", .part_count = 1}));
	append(data, make_model({.name = "nested"}));
	append(data, make_model({.name = "second"}));
	const formats::CemModel model = formats::read_cem(data);
	REQUIRE(model.parts.size() == 2);
	CHECK(model.parts[0].parts.at(0).name == "nested");
	CHECK(model.parts[1].name == "second");
}

TEST_CASE("a model that refers to something missing is rejected")
{
	CHECK_THROWS_AS(formats::read_cem(make_model({.last_index = 4})), formats::FormatError);
	CHECK_THROWS_AS(formats::read_cem(make_model({.material_triangle_count = 3})), formats::FormatError);
	CHECK_THROWS_AS(formats::read_cem(make_model({.material_vertex_count = 5})), formats::FormatError);
	CHECK_THROWS_AS(formats::read_cem(make_model({.material_vertex_count = 3})), formats::FormatError);
	CHECK_THROWS_AS(formats::read_cem(make_model({.part_count = 1})), formats::FormatError);
	CHECK_THROWS_AS(formats::read_cem(make_model({.radius = std::numeric_limits<float>::infinity()})), formats::FormatError);
}

TEST_CASE("endlessly nested parts are rejected")
{
	std::vector<std::byte> data;
	for (int i = 0; i < 1000; i++) append(data, make_model({.part_count = 1}));
	CHECK_THROWS_AS(formats::read_cem(data), formats::FormatError);
}

TEST_CASE("a model of version 1.3 is converted")
{
	const formats::CemModel model = formats::read_cem(make_old_model({}));
	CHECK(model.name == "old model");
	CHECK(model.center == formats::CemVector{1.0f, 2.0f, 3.0f});
	REQUIRE(model.levels.size() == 1);
	CHECK(model.levels[0] == std::vector<uint32_t>{0, 1, 2, 3, 1, 4});
	REQUIRE(model.materials.size() == 2);
	CHECK(model.materials[0].name.empty());
	CHECK(model.materials[0].texture_name == "texture");
	CHECK(model.materials[0].ranges.at(0).first == 0);
	CHECK(model.materials[0].ranges.at(0).count == 1);
	CHECK(model.materials[1].name == "player color");
	CHECK(model.materials[1].texture_name == "texture");
	CHECK(model.materials[1].ranges.at(0).first == 1);
	CHECK(model.materials[1].ranges.at(0).count == 1);
	CHECK(model.materials[1].vertex_count == 5);
	CHECK(model.attachment_point_names == std::vector<std::string>{"attack"});

	REQUIRE(model.frames.size() == 2);
	const std::vector<formats::CemVertex>& vertices = model.frames[1].vertices;
	REQUIRE(vertices.size() == 5);
	CHECK(vertices[0].position == formats::CemVector{10.0f, 0.0f, 0.0f});
	CHECK(vertices[3].position == vertices[2].position);
	CHECK(vertices[4].position == vertices[2].position);
	CHECK(vertices[2].texture_coordinates == std::array<float, 2>{2.0f, 0.75f});
	CHECK(vertices[3].texture_coordinates == std::array<float, 2>{3.0f, 0.75f});
	CHECK(vertices[0].normal == formats::CemVector{-1.0f, 0.0f, 0.0f});
	CHECK(vertices[1].normal == formats::CemVector{0.0f, -1.0f, 0.0f});
	CHECK(vertices[2].normal == formats::CemVector{0.0f, 0.0f, 1.0f});
	for (const float coordinate : vertices[4].normal) CHECK(std::abs(coordinate - 0.57735f) < 0.0001f);
	CHECK(model.frames[1].attachment_points.at(0) == formats::CemVector{10.0f, 5.0f, 6.0f});
	CHECK(model.frames[1].upper_bound == formats::CemVector{12.0f, 0.0f, 0.0f});
}

TEST_CASE("a model of version 1.3 can have parts")
{
	std::vector<std::byte> data = make_old_model({.part_count = 1});
	append(data, make_old_model({}));
	CHECK(formats::read_cem(data).parts.size() == 1);
}

TEST_CASE("a model of version 1.3 that refers to something missing is rejected")
{
	CHECK_THROWS_AS(formats::read_cem(make_old_model({.last_corner = 4})), formats::FormatError);
	CHECK_THROWS_AS(formats::read_cem(make_old_model({.last_point = 3})), formats::FormatError);
	CHECK_THROWS_AS(formats::read_cem(make_old_model({.last_triangle = 2})), formats::FormatError);
	CHECK_THROWS_AS(formats::read_cem(make_old_model({.normal = 41 * 41 * 6})), formats::FormatError);
	CHECK_THROWS_AS(formats::read_cem(make_old_model({.part_count = 1})), formats::FormatError);
}

TEST_CASE("a damaged model is read or rejected, but nothing else happens")
{
	std::vector<std::byte> valid = make_model({.part_count = 1});
	append(valid, make_model({}));
	check_damaged(valid);
}

TEST_CASE("a damaged model of version 1.3 is read or rejected, but nothing else happens")
{
	std::vector<std::byte> valid = make_old_model({.part_count = 1});
	append(valid, make_old_model({}));
	check_damaged(valid);
}
