#include <cstdint>
#include <random>
#include <span>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "formats/byte_writer.hpp"
#include "formats/error.hpp"
#include "formats/sst.hpp"

namespace
{
// every pixel's bytes count up from first_value
void append_image(std::vector<std::byte>& data, uint32_t width, uint32_t height, uint32_t channel_count, uint32_t first_value)
{
	append_u8(data, 0);
	append_u8(data, 0);
	append_u8(data, 0);
	append_u8(data, 2);
	for (int i = 0; i < 9; i++) append_u8(data, 0);
	append_u16(data, width);
	append_u16(data, height);
	append_u8(data, channel_count * 8);
	append_u8(data, channel_count == 4 ? 8 : 0);
	for (uint32_t i = 0; i < width * height * channel_count; i++) append_u8(data, first_value + i);
}

std::vector<std::byte> make_header(uint32_t level_count, uint32_t frame_count, uint32_t width, uint32_t height)
{
	std::vector<std::byte> data;
	append_u8(data, 0);
	append_u8(data, level_count);
	append_u32(data, frame_count);
	append_u32(data, width);
	append_u32(data, height);
	return data;
}

std::vector<std::byte> make_bytes(std::initializer_list<int> values)
{
	std::vector<std::byte> bytes;
	for (const int value : values) bytes.push_back(std::byte(value));
	return bytes;
}
} // namespace

TEST_CASE("a texture's rows and channels are put in order")
{
	std::vector<std::byte> data = make_header(1, 1, 1, 2);
	SECTION("with alpha")
	{
		append_image(data, 1, 2, 4, 1);
		const formats::SstTexture texture = formats::read_sst(data);
		CHECK(texture.levels.at(0).at(0).has_alpha);
		CHECK(texture.levels.at(0).at(0).pixels == make_bytes({7, 6, 5, 8, 3, 2, 1, 4}));
	}
	SECTION("without alpha")
	{
		append_image(data, 1, 2, 3, 1);
		const formats::SstTexture texture = formats::read_sst(data);
		CHECK_FALSE(texture.levels.at(0).at(0).has_alpha);
		CHECK(texture.levels.at(0).at(0).pixels == make_bytes({6, 5, 4, 255, 3, 2, 1, 255}));
	}
}

TEST_CASE("a texture has frames in every mip level")
{
	std::vector<std::byte> data = make_header(3, 2, 4, 2);
	for (const auto& [width, height] : {std::pair(4u, 2u), std::pair(2u, 1u), std::pair(1u, 1u)})
	{
		append_image(data, width, height, 4, 0);
		append_image(data, width, height, 4, 100);
	}
	const formats::SstTexture texture = formats::read_sst(data);
	REQUIRE(texture.levels.size() == 3);
	for (const std::vector<formats::PixelImage>& level : texture.levels) REQUIRE(level.size() == 2);
	CHECK(texture.levels[1][0].width == 2);
	CHECK(texture.levels[1][0].height == 1);
	CHECK(texture.levels[2][1].pixels == make_bytes({102, 101, 100, 103}));
}

TEST_CASE("a damaged texture is read or rejected, but nothing else happens")
{
	std::vector<std::byte> valid = make_header(2, 2, 2, 2);
	for (const uint32_t size : {2u, 1u})
	{
		append_image(valid, size, size, 4, 0);
		append_image(valid, size, size, 4, 0);
	}
	CHECK_NOTHROW(formats::read_sst(valid));
	for (std::size_t size = 0; size < valid.size(); size++) CHECK_THROWS_AS(formats::read_sst(std::span(valid).first(size)), formats::FormatError);

	std::mt19937 random(1);
	const auto read_damaged = [&]
	{
		std::vector<std::byte> damaged = valid;
		for (uint32_t i = 0; i <= random() % 3; i++) damaged[random() % damaged.size()] = std::byte(random() & 0xff);
		try
		{
			formats::read_sst(damaged);
		}
		catch (const formats::FormatError&)
		{
		}
	};
	for (int i = 0; i < 20000; i++) CHECK_NOTHROW(read_damaged());
}

TEST_CASE("a texture can be a TGA file with rows in either order")
{
	std::vector<std::byte> data;
	append_image(data, 1, 2, 3, 1);
	// only images in textures begin with this zero byte
	data.erase(data.begin());
	const formats::SstTexture texture = formats::read_tga_texture(data);
	REQUIRE(texture.levels.size() == 1);
	REQUIRE(texture.levels[0].size() == 1);
	CHECK(texture.levels[0][0].width == 1);
	CHECK(texture.levels[0][0].height == 2);
	CHECK(texture.levels[0][0].pixels == make_bytes({6, 5, 4, 255, 3, 2, 1, 255}));
	constexpr std::size_t descriptor_offset = 17;
	data[descriptor_offset] = std::byte(0x20);
	CHECK(formats::read_tga_texture(data).levels.at(0).at(0).pixels == make_bytes({3, 2, 1, 255, 6, 5, 4, 255}));
	for (std::size_t size = 0; size < data.size(); size++) CHECK_THROWS_AS(formats::read_tga_texture(std::span(data).first(size)), formats::FormatError);
	constexpr std::size_t width_offset = 12;
	data[width_offset] = std::byte(0);
	CHECK_THROWS_AS(formats::read_tga_texture(data), formats::FormatError);
}

TEST_CASE("mouse pointers are transparent where they are blue")
{
	std::vector<std::byte> data;
	append_image(data, 32, 32, 3, 0);
	// it begins with the zero byte that images in textures have
	data.erase(data.begin());
	// the first pixel is the lower left one
	const std::size_t first_pixel = data.size() - 32 * 32 * 3;
	data[first_pixel] = std::byte(0xff);
	data[first_pixel + 1] = std::byte(0);
	data[first_pixel + 2] = std::byte(0);
	const formats::PixelImage image = formats::read_pointer(data);
	CHECK(image.width == 32);
	const std::size_t lower_left = 31 * 32 * 4;
	CHECK(image.pixels[lower_left + 2] == std::byte(0));
	CHECK(image.pixels[lower_left + 3] == std::byte(0));
	CHECK(image.pixels[lower_left + 4 + 3] == std::byte(0xff));
	data.pop_back();
	CHECK_THROWS_AS(formats::read_pointer(data), formats::FormatError);
}
