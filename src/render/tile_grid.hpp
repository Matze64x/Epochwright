#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "vulkan/vulkan.hpp"

namespace render
{
// which parts of the window something is in
struct TileGrid
{
	// in pixels
	static constexpr uint32_t tile_size = 32;

	uint32_t column_count = 0;
	uint32_t row_count = 0;
	// by row, from the top left
	std::vector<bool> tiles;

	TileGrid() = default;
	explicit TileGrid(vk::Extent2D extent) : column_count((extent.width + tile_size - 1) / tile_size), row_count((extent.height + tile_size - 1) / tile_size), tiles(std::size_t(column_count) * row_count) {}
};
} // namespace render
