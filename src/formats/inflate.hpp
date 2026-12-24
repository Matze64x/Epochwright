#pragma once

#include <cstddef>
#include <span>
#include <vector>

namespace formats
{
// Unpacks data packed with the "deflate" method (RFC 1951), which ZIP archives use.
// Throws a FormatError if it is damaged or doesn't unpack to exactly the expected size.
std::vector<std::byte> inflate(std::span<const std::byte> packed, std::size_t unpacked_byte_size);
} // namespace formats
