#include "formats/sst.hpp"

#include <algorithm>
#include <format>
#include <optional>

#include "formats/byte_reader.hpp"
#include "formats/error.hpp"

namespace formats
{
namespace
{
constexpr uint8_t uncompressed_true_color = 2;
constexpr uint32_t max_size = 4096;
constexpr uint32_t pointer_size = 32;
// in a TGA image's descriptor
constexpr uint8_t from_top = 0x20;

// The images are TGA files, of which only the kinds that the game uses are supported. They may have to have a certain size.
PixelImage read_tga(ByteReader& reader, std::optional<uint32_t> expected_width, std::optional<uint32_t> expected_height)
{
	const uint8_t id_byte_size = reader.read_u8();
	const uint8_t color_map_type = reader.read_u8();
	const uint8_t image_type = reader.read_u8();
	reader.read_bytes(5); // the color map, which there is none of
	reader.read_bytes(4); // the origin on the screen
	const uint32_t width = reader.read_u16();
	const uint32_t height = reader.read_u16();
	const uint8_t bit_depth = reader.read_u8();
	const uint8_t descriptor = reader.read_u8();
	if (id_byte_size != 0 || color_map_type != 0 || image_type != uncompressed_true_color) throw FormatError("The texture has an unsupported kind of TGA image");
	if (expected_width.value_or(width) != width || expected_height.value_or(height) != height) throw FormatError(std::format("The texture has an image of {}x{} instead of {}x{}", width, height, *expected_width, *expected_height));
	if (width == 0 || height == 0 || width > max_size || height > max_size) throw FormatError(std::format("The texture has an invalid size of {}x{}", width, height));
	const bool is_from_top = (descriptor & from_top) != 0;
	const bool is_opaque = bit_depth == 24 && (descriptor & ~from_top) == 0;
	const bool has_alpha = bit_depth == 32 && (descriptor & ~from_top) == 8;
	if (!is_opaque && !has_alpha) throw FormatError(std::format("The texture has an unsupported pixel format with {} bits", bit_depth));

	const std::size_t stored_pixel_byte_size = bit_depth / 8u;
	const std::span<const std::byte> stored = reader.read_bytes(std::size_t(width) * height * stored_pixel_byte_size);
	PixelImage image{.width = width, .height = height, .has_alpha = has_alpha, .pixels = std::vector<std::byte>(std::size_t(width) * height * 4)};
	for (std::size_t y = 0; y < height; y++)
	{
		// usually stored from bottom to top
		const std::span<const std::byte> row = stored.subspan((is_from_top ? y : height - 1 - y) * width * stored_pixel_byte_size, width * stored_pixel_byte_size);
		for (std::size_t x = 0; x < width; x++)
		{
			const std::span<const std::byte> source = row.subspan(x * stored_pixel_byte_size, stored_pixel_byte_size);
			const std::span<std::byte> target = std::span(image.pixels).subspan((y * width + x) * 4, 4);
			target[0] = source[2];
			target[1] = source[1];
			target[2] = source[0];
			target[3] = has_alpha ? source[3] : std::byte(0xff);
		}
	}
	return image;
}
} // namespace

SstTexture read_sst(std::span<const std::byte> data)
{
	ByteReader reader(data);
	if (reader.read_u8() != 0) throw FormatError("The data is not an SST texture");
	const uint32_t level_count = reader.read_u8();
	const uint32_t frame_count = reader.read_u32();
	const uint32_t width = reader.read_u32();
	const uint32_t height = reader.read_u32();
	if (level_count == 0 || frame_count == 0) throw FormatError("The texture has no images");
	if (width == 0 || height == 0 || width > max_size || height > max_size) throw FormatError(std::format("The texture has an invalid size of {}x{}", width, height));

	SstTexture texture;
	for (uint32_t level = 0; level < level_count; level++)
	{
		const uint32_t level_width = level < 32 ? std::max(1u, width >> level) : 1;
		const uint32_t level_height = level < 32 ? std::max(1u, height >> level) : 1;
		std::vector<PixelImage>& frames = texture.levels.emplace_back();
		for (uint32_t frame = 0; frame < frame_count; frame++)
		{
			if (reader.read_u8() != 0) throw FormatError("The texture has an unknown value before an image");
			frames.push_back(read_tga(reader, level_width, level_height));
		}
	}
	if (reader.get_remaining() != 0) throw FormatError(std::format("The texture is followed by {} unknown bytes", reader.get_remaining()));
	return texture;
}

SstTexture read_tga_texture(std::span<const std::byte> data)
{
	ByteReader reader(data);
	SstTexture texture;
	texture.levels.push_back({read_tga(reader, std::nullopt, std::nullopt)});
	return texture;
}

std::optional<SstTexture> find_texture(const SsaArchive& archive, const std::string& path)
{
	const SsaArchive::Entry* const sst = archive.find(path + ".sst");
	const SsaArchive::Entry* const tga = archive.find(path + ".tga");
	if (tga && (!sst || tga->file > sst->file)) return read_tga_texture(archive.read(*tga));
	if (sst) return read_sst(archive.read(*sst));
	return std::nullopt;
}

PixelImage read_pointer(std::span<const std::byte> data)
{
	ByteReader reader(data);
	PixelImage image = read_tga(reader, pointer_size, pointer_size);
	if (image.has_alpha) return image;
	image.has_alpha = true;
	for (std::size_t i = 0; i < image.pixels.size(); i += 4)
	{
		const std::span<std::byte> pixel = std::span(image.pixels).subspan(i, 4);
		if (pixel[0] == std::byte(0) && pixel[1] == std::byte(0) && pixel[2] == std::byte(0xff)) std::ranges::fill(pixel, std::byte(0));
	}
	return image;
}
} // namespace formats
