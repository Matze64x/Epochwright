#include <array>
#include <cstdint>
#include <span>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "formats/dcl.hpp"
#include "formats/error.hpp"
#include "formats/implode.hpp"

TEST_CASE("explode unpacks literals")
{
	const std::vector<std::byte> data = to_bytes("Some text, \xff\x80 and more.");
	CHECK(formats::explode(implode_literals(data), data.size()) == data);
	CHECK(formats::explode(implode_literals({}), 0).empty());
}

TEST_CASE("explode unpacks coded literals, a short dictionary and an overlapping match")
{
	// a commonly used example of the format, independent of the writer in these tests
	constexpr std::array<uint8_t, 8> packed{0x00, 0x04, 0x82, 0x24, 0x25, 0x8f, 0x80, 0x7f};
	CHECK(formats::explode(std::as_bytes(std::span(packed)), 13) == to_bytes("AIAIAIAIAIAIA"));
}

TEST_CASE("explode copies matches from the given distance")
{
	for (const uint32_t dictionary_bits : {4u, 5u, 6u})
	{
		ImplodeWriter writer(dictionary_bits);
		for (const std::byte value : to_bytes("abcde")) writer.add_literal(value);
		writer.add_match_of_3(5);
		writer.add_match_of_3(1);
		CHECK(formats::explode(writer.finish(), 11) == to_bytes("abcdeabcccc"));
	}
}

TEST_CASE("explode rejects damaged data")
{
	const std::vector<std::byte> data = to_bytes("some text");
	const std::vector<std::byte> packed = implode_literals(data);

	SECTION("every truncation")
	{
		for (std::size_t size = 0; size < packed.size(); size++) CHECK_THROWS_AS(formats::explode(std::span(packed).first(size), data.size()), formats::FormatError);
	}
	SECTION("a wrong size")
	{
		CHECK_THROWS_AS(formats::explode(packed, data.size() - 1), formats::FormatError);
		CHECK_THROWS_AS(formats::explode(packed, data.size() + 1), formats::FormatError);
		CHECK_THROWS_AS(formats::explode(packed, 0xffffffff), formats::FormatError);
	}
	SECTION("a match that is longer than the expected size")
	{
		ImplodeWriter writer;
		writer.add_literal(std::byte('a'));
		writer.add_match_of_3(1);
		CHECK_THROWS_AS(formats::explode(writer.finish(), 2), formats::FormatError);
	}
	SECTION("a match before the start")
	{
		ImplodeWriter writer;
		writer.add_literal(std::byte('a'));
		writer.add_match_of_3(2);
		CHECK_THROWS_AS(formats::explode(writer.finish(), 4), formats::FormatError);
	}
	SECTION("unknown header values")
	{
		std::vector<std::byte> damaged = packed;
		damaged[0] = std::byte(2);
		CHECK_THROWS_AS(formats::explode(damaged, data.size()), formats::FormatError);
		damaged = packed;
		damaged[1] = std::byte(7);
		CHECK_THROWS_AS(formats::explode(damaged, data.size()), formats::FormatError);
	}
}
