#pragma once

#include <cstddef>
#include <span>

#include "formats/sst.hpp"

namespace formats
{
// the pictures of the campaigns; throws a FormatError if it isn't a valid JPEG file
PixelImage read_jpeg(std::span<const std::byte> data);
} // namespace formats
