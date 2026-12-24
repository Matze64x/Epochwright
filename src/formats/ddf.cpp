#include "formats/ddf.hpp"

#include <algorithm>
#include <charconv>
#include <cstddef>
#include <format>
#include <ranges>

#include "formats/error.hpp"

namespace formats
{
namespace
{
constexpr uint32_t max_depth = 64;
constexpr std::string_view symbols = "{}[]()=|";
// some tables of the third game start with it
constexpr std::string_view byte_order_mark = "\xef\xbb\xbf";

struct Token
{
	enum class Kind : uint8_t
	{
		Word,
		// a text in quotes
		Text,
		Symbol,
		End
	};
	Kind kind;
	std::string_view text;
};

class Reader
{
public:
	explicit Reader(std::string_view text) : text(text.substr(text.starts_with(byte_order_mark) ? byte_order_mark.size() : 0)) { next = read_token(); }

	std::vector<DdfObject> read()
	{
		std::vector<DdfObject> objects;
		while (next.kind != Token::Kind::End)
		{
			// some files have a block closed twice
			if (take("}")) continue;
			DdfObject& object = objects.emplace_back();
			object.type = take_word();
			if (is_word()) object.name = take_word();
			object.value = read_block(0);
		}
		return objects;
	}

private:
	std::string_view text;
	std::size_t position = 0;
	Token next{};

	[[noreturn]] void fail(std::string_view problem) const
	{
		const auto line = 1 + std::ranges::count(text.substr(0, position), '\n');
		throw FormatError(std::format("The table has {} at line {}", problem, line));
	}

	Token read_token()
	{
		while (position < text.size())
		{
			const char c = text[position];
			const std::string_view rest = text.substr(position);
			// commas and semicolons only separate, which spaces do as well
			if (c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == ',' || c == ';') position++;
			else if (rest.starts_with("//") || c == '#') position = std::min(text.find('\n', position), text.size());
			else if (rest.starts_with("/*"))
			{
				const std::size_t end = text.find("*/", position + 2);
				position = end == std::string_view::npos ? text.size() : end + 2;
			}
			else break;
		}
		if (position == text.size()) return Token{Token::Kind::End, {}};
		const std::size_t start = position;
		if (symbols.contains(text[start]))
		{
			position++;
			return Token{Token::Kind::Symbol, text.substr(start, 1)};
		}
		if (text[start] == '"')
		{
			const std::size_t end = text.find_first_of("\"\n", start + 1);
			if (end == std::string_view::npos || text[end] != '"') fail("a text without an end");
			position = end + 1;
			return Token{Token::Kind::Text, text.substr(start + 1, end - start - 1)};
		}
		while (position < text.size() && !symbols.contains(text[position]) && !std::string_view(" \t\r\n,;\"").contains(text[position]) && !text.substr(position).starts_with("//") && !text.substr(position).starts_with("/*")) position++;
		// a few negative numbers have a space after the sign
		if (text.substr(start, position - start) == "-" && position < text.size() && text[position] == ' ')
		{
			position = std::min(text.find_first_not_of("0123456789.", position + 1), text.size());
		}
		return Token{Token::Kind::Word, text.substr(start, position - start)};
	}

	bool is_word() const { return next.kind == Token::Kind::Word || next.kind == Token::Kind::Text; }
	bool is(std::string_view symbol) const { return next.kind == Token::Kind::Symbol && next.text == symbol; }

	bool take(std::string_view symbol)
	{
		if (!is(symbol)) return false;
		next = read_token();
		return true;
	}

	std::string take_word()
	{
		if (!is_word()) fail(next.kind == Token::Kind::End ? "an unexpected end" : std::format("an unexpected \"{}\"", next.text));
		std::string word(next.text);
		next = read_token();
		return word;
	}

	DdfValue read_value(uint32_t depth)
	{
		if (depth > max_depth) fail("too many blocks within each other");
		if (is("{")) return read_block(depth);
		if (is("[") || is("(")) return read_list(depth);
		DdfValue value{.text = take_word()};
		if (!is("{")) return value;
		DdfValue block = read_block(depth);
		block.text = std::move(value.text);
		return block;
	}

	DdfValue read_list(uint32_t depth)
	{
		const std::string_view end = is("[") ? "]" : ")";
		next = read_token();
		DdfValue list{.kind = DdfValue::Kind::List};
		while (!take(end))
		{
			// between flags
			if (take("|")) continue;
			list.items.push_back(read_value(depth + 1));
		}
		return list;
	}

	DdfValue read_block(uint32_t depth)
	{
		if (depth > max_depth) fail("too many blocks within each other");
		if (!take("{")) fail("something else than a block");
		DdfValue block{.kind = DdfValue::Kind::Block};
		// the end of the file ends everything
		while (!take("}") && next.kind != Token::Kind::End)
		{
			DdfEntry& entry = block.entries.emplace_back();
			entry.name = take_word();
			// blocks don't need the sign
			const bool has_sign = take("=");
			// a few values are missing
			if (has_sign && is("}")) continue;
			if (has_sign || is("{") || is("[") || is_word()) entry.value = read_value(depth + 1);
		}
		return block;
	}
};
} // namespace

const DdfValue* DdfValue::find(std::string_view name) const
{
	for (const DdfEntry& entry : entries | std::views::reverse)
	{
		if (is_same_name(entry.name, name)) return &entry.value;
	}
	return nullptr;
}

float DdfValue::get_number() const
{
	float number = 0.0f;
	const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), number);
	if (kind != Kind::Text || error != std::errc() || end != text.data() + text.size()) throw FormatError(std::format("The table has \"{}\" instead of a number", text));
	return number;
}

std::vector<DdfObject> read_ddf(std::string_view text)
{
	return Reader(text).read();
}

bool is_same_name(std::string_view a, std::string_view b)
{
	const auto to_lower = [](char c) { return c >= 'A' && c <= 'Z' ? char(c - 'A' + 'a') : c; };
	return std::ranges::equal(a, b, {}, to_lower, to_lower);
}
} // namespace formats
