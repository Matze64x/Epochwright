#pragma once

#include <cstddef>
#include <span>
#include <string_view>
#include <vector>

namespace formats
{
// The records of a table that is a count followed by that many records of the same size. The name is for error messages.
std::vector<std::span<const std::byte>> read_fixed_records(std::span<const std::byte> data, std::size_t record_byte_size, std::string_view table_name);
} // namespace formats
