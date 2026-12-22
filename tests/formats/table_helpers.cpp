#include "formats/table_helpers.hpp"

#include <span>

#include "formats/byte_writer.hpp"

void append_padding(std::vector<std::byte>& data, std::size_t end)
{
	while (data.size() < end) append_u8(data, 0xff);
}

void append_padded_text(std::vector<std::byte>& data, std::string_view text, std::size_t byte_size)
{
	const std::size_t end = data.size() + byte_size;
	append(data, std::as_bytes(std::span(text)));
	append_u8(data, 0);
	append_padding(data, end);
}
