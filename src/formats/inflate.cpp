#include "formats/inflate.hpp"

#include <algorithm>
#include <array>
#include <cstdint>

#include "formats/byte_reader.hpp"
#include "formats/error.hpp"

namespace formats
{
namespace
{
constexpr uint32_t max_code_length = 15;
// codes up to this length are looked up at once
constexpr uint32_t fast_code_length = 9;
constexpr std::size_t literal_symbol_count = 288;
constexpr std::size_t distance_symbol_count = 32;
constexpr uint32_t end_of_block = 256;
constexpr uint32_t first_length_symbol = 257;
// nothing can be packed tighter than a match of the longest length in two bits
constexpr std::size_t max_ratio = 1032;

// per length or distance symbol, the smallest value it stands for and the number of bits that are added to it
constexpr std::array<uint16_t, 29> length_bases{3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
constexpr std::array<uint8_t, 29> length_extra_bits{0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
constexpr std::array<uint16_t, 30> distance_bases{1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
constexpr std::array<uint8_t, 30> distance_extra_bits{0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
// in which order the lengths of the codes for code lengths are stored
constexpr std::array<uint8_t, 19> length_code_order{16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};

class BitReader
{
public:
	explicit BitReader(std::span<const std::byte> data) : data(data) {}

	// the next bits without taking them; zeros after the end
	uint32_t peek(uint32_t count)
	{
		while (bit_count < count)
		{
			if (position < data.size()) bits |= std::to_integer<uint64_t>(data[position]) << bit_count;
			position++;
			bit_count += 8;
		}
		return uint32_t(bits & ((uint64_t(1) << count) - 1));
	}

	void skip(uint32_t count)
	{
		bits >>= count;
		bit_count -= count;
		if (position > data.size() && (position - data.size()) * 8 > bit_count) throw FormatError("The deflated data ends too early");
	}

	uint32_t read(uint32_t count)
	{
		const uint32_t value = peek(count);
		skip(count);
		return value;
	}

	// what follows the current byte
	std::span<const std::byte> read_bytes(std::size_t count)
	{
		skip(bit_count % 8);
		const std::size_t start = position - bit_count / 8;
		if (start > data.size() || count > data.size() - start) throw FormatError("The deflated data ends too early");
		bits = 0;
		bit_count = 0;
		position = start + count;
		return data.subspan(start, count);
	}

private:
	std::span<const std::byte> data;
	// of the next byte that isn't in the bits yet
	std::size_t position = 0;
	uint64_t bits = 0;
	uint32_t bit_count = 0;
};

// a canonical Huffman code
class HuffmanCode
{
public:
	// a length of zero means that the symbol isn't used
	explicit HuffmanCode(std::span<const uint8_t> lengths)
	{
		for (const uint8_t length : lengths) counts[length]++;
		counts[0] = 0;
		int32_t free_codes = 1;
		std::array<uint16_t, max_code_length + 1> next_codes{};
		std::array<uint16_t, max_code_length + 1> next_indices{};
		for (uint32_t length = 1; length <= max_code_length; length++)
		{
			free_codes = free_codes * 2 - counts[length];
			if (free_codes < 0) throw FormatError("The deflated data has an invalid Huffman code");
			next_codes[length] = uint16_t((next_codes[length - 1] + counts[length - 1]) << 1);
			next_indices[length] = uint16_t(next_indices[length - 1] + counts[length - 1]);
		}
		for (std::size_t symbol = 0; symbol < lengths.size(); symbol++)
		{
			const uint32_t length = lengths[symbol];
			if (length == 0) continue;
			symbols[next_indices[length]++] = uint16_t(symbol);
			const uint32_t code = next_codes[length]++;
			if (length > fast_code_length) continue;
			// the code's highest bit comes first in the data
			uint32_t reversed = 0;
			for (uint32_t i = 0; i < length; i++) reversed |= ((code >> i) & 1) << (length - 1 - i);
			for (uint32_t i = reversed; i < fast_symbols.size(); i += 1u << length) fast_symbols[i] = FastSymbol{uint16_t(symbol), uint8_t(length)};
		}
	}

	uint32_t read_symbol(BitReader& reader) const
	{
		const uint32_t bits = reader.peek(max_code_length);
		const FastSymbol fast = fast_symbols[bits & (fast_symbols.size() - 1)];
		if (fast.length > 0)
		{
			reader.skip(fast.length);
			return fast.symbol;
		}
		int32_t code = 0;
		int32_t first_code = 0;
		int32_t first_index = 0;
		for (uint32_t length = 1; length <= max_code_length; length++)
		{
			code |= int32_t((bits >> (length - 1)) & 1);
			const int32_t count = counts[length];
			if (code - first_code < count)
			{
				reader.skip(length);
				return symbols[std::size_t(first_index + code - first_code)];
			}
			first_index += count;
			first_code = (first_code + count) << 1;
			code <<= 1;
		}
		throw FormatError("The deflated data has an unknown code");
	}

private:
	struct FastSymbol
	{
		uint16_t symbol = 0;
		// zero if the code is longer or doesn't exist
		uint8_t length = 0;
	};

	// per length
	std::array<uint16_t, max_code_length + 1> counts{};
	// sorted by their codes
	std::array<uint16_t, literal_symbol_count> symbols{};
	std::array<FastSymbol, std::size_t(1) << fast_code_length> fast_symbols{};
};

struct BlockCodes
{
	HuffmanCode literals;
	HuffmanCode distances;
};

BlockCodes make_fixed_codes()
{
	std::array<uint8_t, literal_symbol_count> literal_lengths;
	for (std::size_t i = 0; i < literal_lengths.size(); i++) literal_lengths[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
	std::array<uint8_t, distance_symbol_count> distance_lengths;
	distance_lengths.fill(5);
	return BlockCodes{HuffmanCode(literal_lengths), HuffmanCode(distance_lengths)};
}

BlockCodes read_codes(BitReader& reader)
{
	const std::size_t literal_count = reader.read(5) + 257;
	const std::size_t distance_count = reader.read(5) + 1;
	const std::size_t length_code_count = reader.read(4) + 4;
	if (literal_count > literal_symbol_count) throw FormatError("The deflated data has too many codes");
	std::array<uint8_t, length_code_order.size()> length_code_lengths{};
	for (std::size_t i = 0; i < length_code_count; i++) length_code_lengths[length_code_order[i]] = uint8_t(reader.read(3));
	const HuffmanCode length_code(length_code_lengths);

	std::array<uint8_t, literal_symbol_count + distance_symbol_count> lengths{};
	const std::size_t count = literal_count + distance_count;
	std::size_t i = 0;
	while (i < count)
	{
		const uint32_t symbol = length_code.read_symbol(reader);
		if (symbol < 16)
		{
			lengths[i++] = uint8_t(symbol);
			continue;
		}
		if (symbol == 16 && i == 0) throw FormatError("The deflated data repeats a code length before the first");
		const uint8_t repeated = symbol == 16 ? lengths[i - 1] : uint8_t(0);
		const std::size_t repetitions = symbol == 16 ? 3 + reader.read(2) : symbol == 17 ? 3 + reader.read(3) : 11 + reader.read(7);
		if (repetitions > count - i) throw FormatError("The deflated data has too many code lengths");
		std::fill_n(lengths.begin() + std::ptrdiff_t(i), repetitions, repeated);
		i += repetitions;
	}
	return BlockCodes{HuffmanCode(std::span(lengths).first(literal_count)), HuffmanCode(std::span(lengths).subspan(literal_count, distance_count))};
}

void inflate_block(BitReader& reader, const BlockCodes& codes, std::size_t unpacked_byte_size, std::vector<std::byte>& unpacked)
{
	while (true)
	{
		const uint32_t symbol = codes.literals.read_symbol(reader);
		if (symbol == end_of_block) return;
		if (symbol < end_of_block)
		{
			if (unpacked.size() == unpacked_byte_size) throw FormatError("The deflated data is larger than expected");
			unpacked.push_back(std::byte(symbol));
			continue;
		}
		const std::size_t length_index = symbol - first_length_symbol;
		if (length_index >= length_bases.size()) throw FormatError("The deflated data has an unknown length");
		const std::size_t length = length_bases[length_index] + reader.read(length_extra_bits[length_index]);
		const std::size_t distance_index = codes.distances.read_symbol(reader);
		if (distance_index >= distance_bases.size()) throw FormatError("The deflated data has an unknown distance");
		const std::size_t distance = distance_bases[distance_index] + reader.read(distance_extra_bits[distance_index]);
		if (distance > unpacked.size()) throw FormatError("The deflated data refers to something before its start");
		if (length > unpacked_byte_size - unpacked.size()) throw FormatError("The deflated data is larger than expected");
		// the two can overlap, which repeats what is there
		for (std::size_t i = 0; i < length; i++) unpacked.push_back(unpacked[unpacked.size() - distance]);
	}
}
} // namespace

std::vector<std::byte> inflate(std::span<const std::byte> packed, std::size_t unpacked_byte_size)
{
	if (unpacked_byte_size / max_ratio > packed.size()) throw FormatError("The deflated data can't be as large as expected");
	std::vector<std::byte> unpacked;
	unpacked.reserve(unpacked_byte_size);
	BitReader reader(packed);
	bool is_last = false;
	while (!is_last)
	{
		is_last = reader.read(1) == 1;
		const uint32_t type = reader.read(2);
		if (type == 0)
		{
			ByteReader sizes(reader.read_bytes(4));
			const uint16_t size = sizes.read_u16();
			if (sizes.read_u16() != uint16_t(~size)) throw FormatError("The deflated data has a damaged size");
			if (size > unpacked_byte_size - unpacked.size()) throw FormatError("The deflated data is larger than expected");
			const std::span<const std::byte> bytes = reader.read_bytes(size);
			unpacked.insert(unpacked.end(), bytes.begin(), bytes.end());
		}
		else if (type == 1)
		{
			static const BlockCodes fixed_codes = make_fixed_codes();
			inflate_block(reader, fixed_codes, unpacked_byte_size, unpacked);
		}
		else if (type == 2) inflate_block(reader, read_codes(reader), unpacked_byte_size, unpacked);
		else throw FormatError("The deflated data has an unknown kind of block");
	}
	if (unpacked.size() != unpacked_byte_size) throw FormatError("The deflated data is smaller than expected");
	return unpacked;
}
} // namespace formats
