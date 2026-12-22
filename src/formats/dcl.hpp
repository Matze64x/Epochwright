#pragma once

#include <cstddef>
#include <span>
#include <vector>

namespace formats
{
// Unpacks data packed with the "implode" method of the PKWARE Data Compression Library (see docs/formats/ssa.md).
// Throws a FormatError if it is damaged or doesn't unpack to exactly the expected size.
std::vector<std::byte> explode(std::span<const std::byte> packed, std::size_t unpacked_byte_size);
} // namespace formats
