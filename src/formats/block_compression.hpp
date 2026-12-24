#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

#include "formats/sst.hpp"

namespace formats
{
// all store four by four pixels in a block
enum class BlockCompression : uint8_t
{
	// eight bytes, of which some may be transparent
	Dxt1,
	// sixteen bytes, with four bits of alpha per pixel
	Dxt3,
	// sixteen bytes, with alphas between two values
	Dxt5
};

std::size_t get_block_byte_size(BlockCompression compression);
// how many blocks it takes to cover the pixels
std::size_t get_block_count(uint32_t width, uint32_t height);
// the blocks go from left to right, then from top to bottom; throws a FormatError if there are too few
PixelImage unpack_blocks(std::span<const std::byte> blocks, uint32_t width, uint32_t height, BlockCompression compression);
} // namespace formats
