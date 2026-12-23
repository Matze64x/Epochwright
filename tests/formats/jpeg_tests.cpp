#include <array>
#include <cstddef>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "formats/error.hpp"
#include "formats/jpeg.hpp"

TEST_CASE("what isn't a JPEG file is rejected")
{
	CHECK_THROWS_AS(formats::read_jpeg({}), formats::FormatError);
	const std::vector<std::byte> noise(100, std::byte(0x5a));
	CHECK_THROWS_AS(formats::read_jpeg(noise), formats::FormatError);
	// only its start
	const std::array<std::byte, 4> start{std::byte(0xff), std::byte(0xd8), std::byte(0xff), std::byte(0xe0)};
	CHECK_THROWS_AS(formats::read_jpeg(start), formats::FormatError);
}
