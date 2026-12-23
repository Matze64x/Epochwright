#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <span>
#include <string_view>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "formats/byte_writer.hpp"
#include "formats/error.hpp"
#include "formats/table_helpers.hpp"
#include "formats/tech_tree.hpp"

namespace
{
void append_tech(std::vector<std::byte>& data, std::string_view name, uint32_t id, std::initializer_list<uint32_t> producer_ids, std::size_t byte_size)
{
	std::vector<std::byte> record;
	append_padded_text(record, name);
	append_padding(record, 104);
	append_u32(record, id);
	append_u32(record, 2);
	append_u32(record, 8);
	append_u32(record, id == 1071 ? 303 : 0xffffffff);
	append_padding(record, 124);
	append_u32(record, 10);
	append_u32(record, 20);
	append_padding(record, 136);
	append_u32(record, 30);
	append_padding(record, 144);
	append_u32(record, 40);
	append_u32(record, 50);
	append_u32(record, 32000);
	append_u32(record, id == 1071 ? 1070 : 0xffffffff);
	append_padding(record, 172);
	append_u32(record, id == 1071 ? 34 : 0xffffffff);
	append_u32(record, 249);
	append_padding(record, 184);
	append_u32(record, 29000);
	// something that a unit does with its energy
	append_u32(record, id == 1071 ? 5 : 1);
	append_padding(record, 204);
	append_u32(record, 7);
	append_padding(record, byte_size);
	append_u32(record, producer_ids.size());
	for (const uint32_t producer_id : producer_ids) append_u32(record, producer_id);
	append(data, record);
}

std::vector<std::byte> make_tech_tree(std::size_t byte_size = 264)
{
	std::vector<std::byte> data;
	append_u32(data, 2);
	append_tech(data, "First epoch", 0, {}, byte_size);
	append_tech(data, "Barracks", 1071, {32, 480}, byte_size);
	append_tech(data, "", 0, {}, byte_size);
	append_u32(data, 0);
	append_tech(data, "Second epoch", 1, {35}, byte_size);
	return data;
}
} // namespace

TEST_CASE("a tech tree has the techs of every epoch")
{
	const std::vector<formats::TechEpoch> epochs = formats::read_tech_tree(make_tech_tree());
	REQUIRE(epochs.size() == 2);
	CHECK(epochs[0].advance.name == "First epoch");
	CHECK(epochs[1].advance.name == "Second epoch");
	CHECK(epochs[1].advance.producer_ids == std::vector<uint32_t>{35});
	CHECK(epochs[1].techs.empty());
	REQUIRE(epochs[0].techs.size() == 2);
	const formats::TechEntry& tech = epochs[0].techs[0];
	CHECK(tech.name == "Barracks");
	CHECK(tech.id == 1071);
	CHECK(tech.first_epoch == 2);
	CHECK(tech.last_epoch == 8);
	CHECK(tech.event_index == 303);
	CHECK(tech.required_id == 1070);
	CHECK(!epochs[1].advance.required_id);
	CHECK(tech.description_string_id == 29000);
	CHECK(!epochs[1].advance.event_index);
	CHECK(tech.costs.wood == 10);
	CHECK(tech.costs.stone == 20);
	CHECK(tech.costs.gold == 30);
	CHECK(tech.costs.iron == 40);
	CHECK(tech.costs.food == 50);
	CHECK(tech.duration_ms == 32000);
	CHECK(tech.object_id == 34);
	CHECK(!epochs[1].advance.object_id);
	CHECK(tech.button_id == 249);
	CHECK(tech.power == 7);
	CHECK(!epochs[1].advance.power);
	CHECK(tech.producer_ids == std::vector<uint32_t>{32, 480});
}

TEST_CASE("a tech of the expansion has one more column")
{
	const std::vector<std::byte> data = make_tech_tree(268);
	const std::vector<formats::TechEpoch> epochs = formats::read_tech_tree(data, formats::GameVersion::Expansion);
	REQUIRE(epochs.size() == 2);
	REQUIRE(epochs[0].techs.size() == 2);
	CHECK(epochs[0].techs[0].producer_ids == std::vector<uint32_t>{32, 480});
	CHECK(epochs[1].advance.name == "Second epoch");
	// the padding sets all of its flags
	CHECK(epochs[0].techs[0].is_for_scenarios);
	std::vector<std::byte> for_skirmishes = data;
	constexpr std::size_t second_tech_offset = 4 + 268 + 4;
	for_skirmishes[second_tech_offset + 245] = std::byte(0);
	CHECK_FALSE(formats::read_tech_tree(for_skirmishes, formats::GameVersion::Expansion)[0].techs[0].is_for_scenarios);
	CHECK_THROWS_AS(formats::read_tech_tree(data), formats::FormatError);
}

TEST_CASE("a damaged tech tree is rejected")
{
	std::vector<std::byte> data = make_tech_tree();
	SECTION("every truncation, except between two epochs")
	{
		const std::size_t first_epoch_byte_size = 4 + 3 * 268 + 2 * 4;
		for (std::size_t size = 1; size < data.size(); size++)
		{
			if (size != first_epoch_byte_size) CHECK_THROWS_AS(formats::read_tech_tree(std::span(data).first(size)), formats::FormatError);
		}
	}
	SECTION("bytes at the end")
	{
		append_u8(data, 0);
		CHECK_THROWS_AS(formats::read_tech_tree(data), formats::FormatError);
	}
}
