#include "formats/block_compression.hpp"

#include <algorithm>
#include <array>

#include "formats/byte_reader.hpp"
#include "formats/error.hpp"

namespace formats
{
namespace
{
constexpr uint32_t block_size = 4;

using Color = std::array<uint32_t, 4>;

Color unpack_color(uint32_t color)
{
	const uint32_t red = color >> 11;
	const uint32_t green = (color >> 5) & 63;
	const uint32_t blue = color & 31;
	return {red << 3 | red >> 2, green << 2 | green >> 4, blue << 3 | blue >> 2, 255};
}

// between the first two; or only up to the sixth, with nothing and all as the others
std::array<uint32_t, 8> make_alphas(uint32_t first, uint32_t second)
{
	std::array<uint32_t, 8> alphas{first, second, 0, 0, 0, 0, 0, 255};
	const uint32_t step_count = first > second ? 7 : 5;
	for (uint32_t i = 1; i < step_count; i++) alphas[i + 1] = (first * (step_count - i) + second * i) / step_count;
	return alphas;
}

Color mix(const Color& a, uint32_t weight_a, const Color& b, uint32_t weight_b)
{
	Color mixed;
	for (std::size_t i = 0; i < mixed.size(); i++) mixed[i] = (a[i] * weight_a + b[i] * weight_b) / (weight_a + weight_b);
	return mixed;
}
} // namespace

std::size_t get_block_byte_size(BlockCompression compression)
{
	return compression == BlockCompression::Dxt1 ? 8 : 16;
}

std::size_t get_block_count(uint32_t width, uint32_t height)
{
	return std::size_t((width + block_size - 1) / block_size) * ((height + block_size - 1) / block_size);
}

PixelImage unpack_blocks(std::span<const std::byte> blocks, uint32_t width, uint32_t height, BlockCompression compression)
{
	if (blocks.size() / get_block_byte_size(compression) < get_block_count(width, height)) throw FormatError("The texture has too few blocks");
	ByteReader reader(blocks);
	PixelImage image{.width = width, .height = height, .has_alpha = false, .pixels = std::vector<std::byte>(std::size_t(width) * height * 4)};
	for (uint32_t top = 0; top < height; top += block_size)
	{
		for (uint32_t left = 0; left < width; left += block_size)
		{
			uint64_t alphas = 0;
			if (compression != BlockCompression::Dxt1)
			{
				alphas = reader.read_u32();
				alphas |= uint64_t(reader.read_u32()) << 32;
			}
			const std::array<uint32_t, 8> steps = make_alphas(uint32_t(alphas & 255), uint32_t((alphas >> 8) & 255));
			const uint32_t first = reader.read_u16();
			const uint32_t second = reader.read_u16();
			std::array<Color, 4> colors{unpack_color(first), unpack_color(second)};
			const bool has_four_colors = compression != BlockCompression::Dxt1 || first > second;
			colors[2] = has_four_colors ? mix(colors[0], 2, colors[1], 1) : mix(colors[0], 1, colors[1], 1);
			// otherwise it stays black and transparent
			if (has_four_colors) colors[3] = mix(colors[0], 1, colors[1], 2);
			const uint32_t indices = reader.read_u32();
			for (uint32_t i = 0; i < block_size * block_size; i++)
			{
				const uint32_t x = left + i % block_size;
				const uint32_t y = top + i / block_size;
				if (x >= width || y >= height) continue;
				Color color = colors[(indices >> (2 * i)) & 3];
				if (compression == BlockCompression::Dxt3) color[3] = uint32_t((alphas >> (4 * i)) & 15) * 17;
				if (compression == BlockCompression::Dxt5) color[3] = steps[(alphas >> (16 + 3 * i)) & 7];
				if (color[3] != 255) image.has_alpha = true;
				std::ranges::transform(color, image.pixels.begin() + std::ptrdiff_t((std::size_t(y) * width + x) * 4), [](uint32_t value) { return std::byte(value); });
			}
		}
	}
	return image;
}
} // namespace formats
