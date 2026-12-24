#include <cstddef>
#include <cstdint>
#include <cstring>
#include <random>
#include <string_view>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "formats/error.hpp"
#include "formats/library_image.hpp"

namespace
{
constexpr uint32_t base = 0x10000000;
constexpr uint32_t header_position = 0x40;
constexpr uint32_t optional_header_size = 224;
constexpr uint32_t section_position = 0x200;
constexpr uint32_t section_address = 0x1000;
constexpr uint32_t section_size = 0x200;

void put(std::vector<std::byte>& data, std::size_t position, uint32_t value, std::size_t size = 4)
{
	std::memcpy(data.data() + position, &value, size);
}

void put(std::vector<std::byte>& data, std::size_t position, std::string_view text)
{
	std::memcpy(data.data() + position, text.data(), text.size());
}

// one section with a function that is called "Start" and one that is needed from the system
std::vector<std::byte> make_library()
{
	std::vector<std::byte> data(section_position + section_size);
	put(data, 0, 0x5a4d, 2);
	put(data, 60, header_position);
	put(data, header_position, 0x4550);
	put(data, header_position + 4, 0x14c, 2);
	put(data, header_position + 6, 1, 2);
	put(data, header_position + 20, optional_header_size, 2);
	const std::size_t optional = header_position + 24;
	put(data, optional, 0x10b, 2);
	put(data, optional + 28, base);
	put(data, optional + 56, 0x3000);
	put(data, optional + 92, 2);
	put(data, optional + 96, section_address + 0x20);
	put(data, optional + 100, 40);
	put(data, optional + 104, section_address + 0x80);
	put(data, optional + 108, 40);
	const std::size_t section = optional + optional_header_size;
	put(data, section, ".text");
	put(data, section + 8, 0x800);
	put(data, section + 12, section_address);
	put(data, section + 16, section_size);
	put(data, section + 20, section_position);
	// the function
	put(data, section_position, 0xc3, 1);
	// what others can call
	const std::size_t exports = section_position + 0x20;
	put(data, exports + 20, 1);
	put(data, exports + 24, 1);
	put(data, exports + 28, section_address + 0x50);
	put(data, exports + 32, section_address + 0x54);
	put(data, exports + 36, section_address + 0x58);
	put(data, section_position + 0x50, section_address);
	put(data, section_position + 0x54, section_address + 0x60);
	put(data, section_position + 0x60, "Start");
	// what it calls
	const std::size_t imports = section_position + 0x80;
	put(data, imports, section_address + 0xc0);
	put(data, imports + 12, section_address + 0xe0);
	put(data, imports + 16, section_address + 0xd0);
	put(data, section_position + 0xc0, section_address + 0xf0);
	put(data, section_position + 0xe0, "KERNEL32.dll");
	put(data, section_position + 0xf2, "HeapAlloc");
	return data;
}
} // namespace

TEST_CASE("a library is laid out as in memory")
{
	const formats::LibraryImage image = formats::read_library_image(make_library());
	CHECK(image.base == base);
	REQUIRE(image.bytes.size() == 0x3000);
	CHECK(image.bytes[section_address] == std::byte(0xc3));
	REQUIRE(image.exports.size() == 1);
	CHECK(image.exports.at("Start") == base + section_address);
	REQUIRE(image.imports.size() == 1);
	CHECK(image.imports.at(base + section_address + 0xd0) == "HeapAlloc");
}

TEST_CASE("bad libraries are rejected")
{
	std::vector<std::byte> data = make_library();
	SECTION("something else")
	{
		data[0] = std::byte(0);
	}
	SECTION("for another processor")
	{
		put(data, header_position + 4, 0x8664, 2);
	}
	SECTION("cut off")
	{
		data.resize(section_position + 16);
	}
	SECTION("a section outside of it")
	{
		put(data, header_position + 24 + optional_header_size + 12, 0x2fff);
	}
	SECTION("too large")
	{
		put(data, header_position + 24 + 56, 0x7fffffff);
	}
	CHECK_THROWS_AS(formats::read_library_image(data), formats::FormatError);
}

TEST_CASE("a damaged library causes nothing but format errors")
{
	const std::vector<std::byte> original = make_library();
	std::mt19937 random(7);
	for (int i = 0; i < 3000; i++)
	{
		std::vector<std::byte> data = original;
		for (int j = 0; j < 4; j++) data[random() % data.size()] = std::byte(random());
		try
		{
			formats::read_library_image(data);
		}
		catch (const formats::FormatError&)
		{
			continue;
		}
	}
	SUCCEED();
}
