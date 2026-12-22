#pragma once

#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <span>
#include <string_view>
#include <vector>

void append_u8(std::vector<std::byte>& data, std::size_t value);
void append_u16(std::vector<std::byte>& data, std::size_t value);
void append_u32(std::vector<std::byte>& data, std::size_t value);
void append_f32(std::vector<std::byte>& data, std::initializer_list<float> values);
void append(std::vector<std::byte>& data, std::span<const std::byte> bytes);
// in the way of ByteReader::read_string()
void append_string(std::vector<std::byte>& data, std::string_view text);
