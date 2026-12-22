#include "formats/implode.hpp"

ImplodeWriter::ImplodeWriter(uint32_t dictionary_bits) : dictionary_bits(dictionary_bits)
{
	bytes.push_back(std::byte(0));
	bytes.push_back(std::byte(dictionary_bits));
}

void ImplodeWriter::add_literal(std::byte value)
{
	add_bits(0, 1);
	add_bits(std::to_integer<uint32_t>(value), 8);
}

void ImplodeWriter::add_match_of_3(uint32_t distance)
{
	add_bits(1, 1);
	// length 3 is the only length with a two bit code, and distance symbol 0 the only distance with one; both are all ones
	add_bits(0b11, 2);
	add_bits(0b11, 2);
	add_bits(distance - 1, dictionary_bits);
}

std::vector<std::byte> ImplodeWriter::finish()
{
	add_bits(1, 1);
	// the code of the last length symbol is seven zeros, and its extra bits are all ones for the end of the data
	add_bits(0, 7);
	add_bits(0xff, 8);
	return bytes;
}

void ImplodeWriter::add_bits(uint32_t value, uint32_t count)
{
	for (uint32_t i = 0; i < count; i++)
	{
		if (bit_count % 8 == 0) bytes.push_back(std::byte(0));
		bytes.back() |= std::byte(((value >> i) & 1) << (bit_count % 8));
		bit_count++;
	}
}

std::vector<std::byte> to_bytes(std::string_view text)
{
	const std::span<const std::byte> bytes = std::as_bytes(std::span(text));
	return std::vector<std::byte>(bytes.begin(), bytes.end());
}

std::vector<std::byte> implode_literals(std::span<const std::byte> data)
{
	ImplodeWriter writer;
	for (const std::byte value : data) writer.add_literal(value);
	return writer.finish();
}
