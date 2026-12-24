#include <array>
#include <cstdint>
#include <random>
#include <span>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "formats/byte_writer.hpp"
#include "formats/error.hpp"
#include "formats/implode.hpp"
#include "formats/inflate.hpp"

namespace
{
// both were packed with zlib, so independently of the code here
constexpr std::array<uint8_t, 15> fixed_block{0x73, 0xf4, 0x74, 0x44, 0x40, 0x85, 0xc4, 0xbc, 0x14, 0x85, 0xdc, 0xfc, 0xa2, 0x54, 0x00};
constexpr std::array<uint8_t, 115> dynamic_block{0xe5, 0xce, 0x81, 0x01, 0x44, 0x11, 0x08, 0x00, 0xd0, 0x59, 0x43, 0x8a, 0x88, 0xa2, 0x6f, 0xfd, 0x1b, 0xe4, 0xde, 0x04, 0x0f, 0x12, 0x76, 0xcb, 0x8a, 0x57, 0x3b, 0x73, 0x5f, 0x51, 0x37, 0x9e, 0xc1, 0x58, 0x90, 0xe7, 0x25, 0xe7, 0x67, 0x53, 0x86, 0x3a, 0xb4, 0xc3, 0x6f, 0x0b, 0x13, 0x8b, 0x41, 0x0f, 0xc9, 0xd7, 0xd6, 0xb2, 0x28, 0xe3, 0x8d, 0x7c, 0x54, 0xfa, 0x58, 0xb7, 0x4c, 0x50, 0x82, 0xeb, 0x7e, 0x81, 0x77, 0x5e, 0xf5, 0xb3, 0xa5, 0xcb, 0x1f, 0x6d, 0xf4, 0x5e, 0x5e, 0x04, 0xa0, 0x9c, 0xea, 0x2d, 0x87, 0x9b, 0x47, 0x96, 0xcb, 0x31, 0x29, 0xa7, 0x54, 0x58, 0xbf, 0xf6, 0xcd, 0x0a, 0x71, 0x23, 0x91, 0x3e, 0x81, 0x2d, 0x84, 0x48, 0x62, 0x79, 0xa6, 0xdd, 0x0a, 0xc0, 0x7f, 0x05, 0x7f};

std::vector<std::byte> make_dynamic_text()
{
	std::vector<std::byte> text;
	for (uint32_t i = 0; i < 400; i++) text.push_back(std::byte('a' + (i * i + i / 7) % 23));
	return text;
}
} // namespace

TEST_CASE("inflate unpacks a block with the fixed codes and overlapping matches")
{
	CHECK(formats::inflate(std::as_bytes(std::span(fixed_block)), 22) == to_bytes("AIAIAIAIAIAIA and more"));
}

TEST_CASE("inflate unpacks a block with codes of its own")
{
	CHECK(formats::inflate(std::as_bytes(std::span(dynamic_block)), 400) == make_dynamic_text());
}

TEST_CASE("inflate unpacks stored blocks, also before others")
{
	std::vector<std::byte> packed;
	append_u8(packed, 0);
	append_u16(packed, 3);
	append_u16(packed, 0xfffc);
	append(packed, to_bytes("abc"));
	append(packed, std::as_bytes(std::span(fixed_block)));
	CHECK(formats::inflate(packed, 25) == to_bytes("abcAIAIAIAIAIAIA and more"));
}

TEST_CASE("inflate rejects data of another size than expected")
{
	const std::span<const std::byte> packed = std::as_bytes(std::span(fixed_block));
	CHECK_THROWS_AS(formats::inflate(packed, 21), formats::FormatError);
	CHECK_THROWS_AS(formats::inflate(packed, 23), formats::FormatError);
	CHECK_THROWS_AS(formats::inflate(packed, std::size_t(1) << 40), formats::FormatError);
	CHECK_THROWS_AS(formats::inflate({}, 0), formats::FormatError);
}

TEST_CASE("inflate rejects damaged data or unpacks something else, but nothing else happens")
{
	const std::span<const std::byte> valid = std::as_bytes(std::span(dynamic_block));
	const auto check = [](std::span<const std::byte> data)
	{
		try
		{
			formats::inflate(data, 400);
		}
		catch (const formats::FormatError&)
		{
		}
	};
	for (std::size_t size = 0; size < valid.size(); size++) CHECK_THROWS_AS(formats::inflate(valid.first(size), 400), formats::FormatError);
	std::mt19937 random(1);
	for (int i = 0; i < 20000; i++)
	{
		std::vector<std::byte> damaged(valid.begin(), valid.end());
		for (uint32_t j = 0; j <= random() % 3; j++) damaged[random() % damaged.size()] = std::byte(random() & 0xff);
		REQUIRE_NOTHROW(check(damaged));
	}
}
