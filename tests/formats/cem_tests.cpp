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

TEST_CASE("a damaged model is read or rejected, but nothing else happens")
{
	std::vector<std::byte> valid = make_model({.part_count = 1});
	append(valid, make_model({}));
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
