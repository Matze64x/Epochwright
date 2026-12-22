#include "formats/dcl.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <format>

#include "formats/error.hpp"

namespace formats
{
namespace
{
constexpr std::size_t max_code_length = 13;
constexpr std::size_t max_symbol_count = 256;

// Run lengths of code lengths, from which the format's fixed Huffman codes follow: the low four bits are a code length,
// the high four bits how many further symbols share it.
constexpr std::array<uint8_t, 98> literal_code_lengths{
	11, 124, 8, 7, 28, 7, 188, 13, 76, 4, 10, 8, 12, 10, 12, 10, 8, 23, 8, 9, 7, 6, 7, 8, 7, 6, 55, 8, 23, 24, 12, 11, 7, 9,
	11, 12, 6, 7, 22, 5, 7, 24, 6, 11, 9, 6, 7, 22, 7, 11, 38, 7, 9, 8, 25, 11, 8, 11, 9, 12, 8, 12, 5, 38, 5, 38, 5, 11, 7,
	5, 6, 21, 6, 10, 53, 8, 7, 24, 10, 27, 44, 253, 253, 253, 252, 252, 252, 13, 12, 45, 12, 45, 12, 61, 12, 45, 44, 173};
constexpr std::array<uint8_t, 6> length_code_lengths{2, 35, 36, 53, 38, 23};
constexpr std::array<uint8_t, 7> distance_code_lengths{2, 20, 53, 230, 247, 151, 248};

// per length symbol, the shortest length it stands for and the number of bits that are added to it
constexpr std::array<uint16_t, 16> length_bases{3, 2, 4, 5, 6, 7, 8, 9, 10, 12, 16, 24, 40, 72, 136, 264};
constexpr std::array<uint8_t, 16> length_extra_bits{0, 0, 0, 0, 0, 0, 0, 0, 1, 2, 3, 4, 5, 6, 7, 8};
constexpr std::size_t end_of_data_length = 519;

class BitReader
{
public:
	explicit BitReader(std::span<const std::byte> data) : data(data) {}

	uint32_t read(uint32_t count)
	{
		while (available < count)
		{
			if (position == data.size()) throw FormatError("The packed data ends early");
			buffer |= std::to_integer<uint32_t>(data[position++]) << available;
			available += 8;
		}
		const uint32_t value = buffer & ((1u << count) - 1);
		buffer >>= count;
		available -= count;
		return value;
	}

private:
	std::span<const std::byte> data;
	std::size_t position = 0;
	uint32_t buffer = 0;
	uint32_t available = 0;
};

// A canonical Huffman code: codes of the same length are consecutive numbers, given to the symbols in order.
class HuffmanCode
{
public:
	template<std::size_t run_count>
	explicit constexpr HuffmanCode(const std::array<uint8_t, run_count>& runs)
	{
		std::array<uint8_t, max_symbol_count> lengths{};
		std::size_t symbol_count = 0;
		for (const uint8_t run : runs)
		{
			for (int i = 0; i <= run >> 4; i++) lengths[symbol_count++] = uint8_t(run & 15);
		}
		for (std::size_t i = 0; i < symbol_count; i++) counts[lengths[i]]++;
		std::array<uint16_t, max_code_length + 2> offsets{};
		for (std::size_t length = 1; length <= max_code_length; length++) offsets[length + 1] = uint16_t(offsets[length] + counts[length]);
		for (std::size_t i = 0; i < symbol_count; i++) symbols[offsets[lengths[i]]++] = uint8_t(i);
	}

	uint32_t read_symbol(BitReader& bits) const
	{
		uint32_t code = 0;
		uint32_t first_code = 0;
		uint32_t first_symbol = 0;
		for (std::size_t length = 1; length <= max_code_length; length++)
		{
			// the format stores codes with inverted bits
			code = (code << 1) | (bits.read(1) ^ 1);
			first_code <<= 1;
			const uint32_t count = counts[length];
			if (code < first_code + count) return symbols[first_symbol + code - first_code];
			first_code += count;
			first_symbol += count;
		}
		throw FormatError("The packed data has an invalid code");
	}

private:
	std::array<uint16_t, max_code_length + 1> counts{};
	std::array<uint8_t, max_symbol_count> symbols{};
};

constexpr HuffmanCode literal_code(literal_code_lengths);
constexpr HuffmanCode length_code(length_code_lengths);
constexpr HuffmanCode distance_code(distance_code_lengths);
} // namespace

std::vector<std::byte> explode(std::span<const std::byte> packed, std::size_t unpacked_byte_size)
{
	BitReader bits(packed);
	const uint32_t literal_mode = bits.read(8);
	const uint32_t dictionary_bits = bits.read(8);
	if (literal_mode > 1) throw FormatError(std::format("Unknown literal mode {} in the packed data", literal_mode));
	if (dictionary_bits < 4 || dictionary_bits > 6) throw FormatError(std::format("Unknown dictionary size {} in the packed data", dictionary_bits));

	std::vector<std::byte> unpacked;
	// the size may be damaged too, so it doesn't decide alone how much memory is taken up front
	unpacked.reserve(std::min(unpacked_byte_size, packed.size() * 16));
	while (true)
	{
		if (bits.read(1) == 0)
		{
			if (unpacked.size() == unpacked_byte_size) throw FormatError("The packed data is longer than expected");
			unpacked.push_back(std::byte(literal_mode == 1 ? literal_code.read_symbol(bits) : bits.read(8)));
			continue;
		}
		const uint32_t length_symbol = length_code.read_symbol(bits);
		const std::size_t length = length_bases[length_symbol] + bits.read(length_extra_bits[length_symbol]);
		if (length == end_of_data_length) break;
		// the shortest matches are only worth it nearby, so they have fewer distance bits
		const uint32_t low_bits = length == 2 ? 2 : dictionary_bits;
		const uint32_t distance_symbol = distance_code.read_symbol(bits);
		const std::size_t distance = (std::size_t(distance_symbol) << low_bits) + bits.read(low_bits) + 1;
		if (distance > unpacked.size()) throw FormatError("The packed data refers to bytes before its start");
		if (length > unpacked_byte_size - unpacked.size()) throw FormatError("The packed data is longer than expected");
		// byte by byte, since a match may overlap the bytes it produces
		for (std::size_t i = 0; i < length; i++) unpacked.push_back(unpacked[unpacked.size() - distance]);
	}
	if (unpacked.size() != unpacked_byte_size) throw FormatError(std::format("The packed data has {} bytes instead of {}", unpacked.size(), unpacked_byte_size));
	return unpacked;
}
} // namespace formats
