#pragma once

#include <cstddef>
#include <span>
#include <vector>

namespace formats
{
// Packed data with a header, "PK01", as in archives and scenarios (see docs/formats/ssa.md).
bool is_packed_block(std::span<const std::byte> data);
std::vector<std::byte> unpack_block(std::span<const std::byte> data);
} // namespace formats
