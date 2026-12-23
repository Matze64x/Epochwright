#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "formats/ssa.hpp"

namespace formats
{
// four bytes per pixel in the order red, green, blue, alpha; rows from top to bottom
struct PixelImage
{
	uint32_t width = 0;
	uint32_t height = 0;
	// if not, all alpha values are 255
	bool has_alpha = false;
	std::vector<std::byte> pixels;
};

// The game's textures (see docs/formats/sst.md).
struct SstTexture
{
	// Per mip level, starting with the largest, the images: either the frames of an animation or what CemMaterial::texture_index
	// refers to. Every level has as many images as the first, and half its predecessor's size.
	std::vector<std::vector<PixelImage>> levels;
};

SstTexture read_sst(std::span<const std::byte> data);
// The expansion also has textures that are TGA files. Some have something after the image.
SstTexture read_tga_texture(std::span<const std::byte> data);
// Of either kind, by its path without the extension; none if there isn't one. That of the file that was added last counts.
std::optional<SstTexture> find_texture(const SsaArchive& archive, const std::string& path);
// one of the mouse pointers, which are images on their own; blue is transparent there
PixelImage read_pointer(std::span<const std::byte> data);
} // namespace formats
