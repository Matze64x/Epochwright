#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

std::vector<std::byte> make_chunk(std::string_view id, const std::vector<std::byte>& content);
// the kind is RIFF or LIST
std::vector<std::byte> make_list(std::string_view kind, std::string_view id, const std::vector<std::vector<std::byte>>& chunks);

// an instrument for the keys from 10 to 100, whose sample is a loud square wave of eight samples per period at 3520 Hz
std::vector<std::byte> make_dls(std::size_t sample_count, uint32_t loop_start, uint32_t loop_length);
// four bars at 120 quarters per minute, for the files below; the instrument above is on channel 5
std::vector<std::byte> make_segment();
// a part with a note in a bar, and patterns of a bar with it: an introduction, a calm, a tense and a lively one, and an ending
std::vector<std::byte> make_style();
