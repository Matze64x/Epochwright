#pragma once

#include <cstddef>
#include <string_view>
#include <vector>

// fills up with a value that no column has by chance, as columns that aren't read must not matter
void append_padding(std::vector<std::byte>& data, std::size_t end);
// a field of fixed size with leftovers after the terminator, as in the game's tables
void append_padded_text(std::vector<std::byte>& data, std::string_view text, std::size_t byte_size = 100);
