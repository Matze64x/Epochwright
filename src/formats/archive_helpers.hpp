#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace formats
{
// throws a std::runtime_error if the file doesn't have that much
std::vector<std::byte> read_file_range(const std::filesystem::path& path, uint64_t offset, uint64_t byte_size);
// what the games consider to be the same name: in lower case (only ASCII letters) and with forward slashes
std::string normalize_entry_name(std::string_view name);
} // namespace formats
