#include "formats/jpeg.hpp"

#include <climits>
#include <memory>

#include "formats/error.hpp"

#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#define STBI_ONLY_JPEG
#define STBI_NO_STDIO
#define STBI_NO_LINEAR
#define STBI_NO_HDR
#if defined(__GNUC__)
	#pragma GCC diagnostic push
	#pragma GCC diagnostic ignored "-Wunused-function"
#elif defined(_MSC_VER)
	#pragma warning(push)
	#pragma warning(disable : 4505)
#endif
#include <stb_image.h>
#if defined(__GNUC__)
	#pragma GCC diagnostic pop
#elif defined(_MSC_VER)
	#pragma warning(pop)
#endif

namespace formats
{
PixelImage read_jpeg(std::span<const std::byte> data)
{
	constexpr int max_side_length = 8192;
	constexpr int channel_count = 4;
	const stbi_uc* const bytes = reinterpret_cast<const stbi_uc*>(data.data());
	int width = 0;
	int height = 0;
	int file_channel_count = 0;
	if (data.size() > INT_MAX || stbi_info_from_memory(bytes, int(data.size()), &width, &height, &file_channel_count) == 0) throw FormatError("The picture is not a JPEG file");
	if (width <= 0 || height <= 0 || width > max_side_length || height > max_side_length) throw FormatError("The picture has an invalid size");
	const std::unique_ptr<stbi_uc, decltype(&stbi_image_free)> pixels(stbi_load_from_memory(bytes, int(data.size()), &width, &height, &file_channel_count, channel_count), &stbi_image_free);
	if (!pixels) throw FormatError("The picture is damaged");
	const std::byte* const first = reinterpret_cast<const std::byte*>(pixels.get());
	return PixelImage{.width = uint32_t(width), .height = uint32_t(height), .has_alpha = false, .pixels = std::vector<std::byte>(first, first + std::size_t(width) * std::size_t(height) * channel_count)};
}
} // namespace formats
