#include "formats/xml.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <format>
#include <string>
#include <utility>

#include "formats/error.hpp"

namespace formats
{
namespace
{
constexpr uint32_t max_depth = 64;
constexpr std::string_view blanks = " \t\r\n";
constexpr std::string_view byte_order_mark = "\xef\xbb\xbf";

class Reader
{
public:
	explicit Reader(std::string_view text) : text(text) {}

	DdfValue read()
	{
		if (starts_with(byte_order_mark)) position += byte_order_mark.size();
		skip_unread();
		DdfEntry root = read_element(0);
		skip_unread();
		if (position != text.size()) fail("something after its end");
		return std::move(root.value);
	}

private:
	std::string_view text;
	std::size_t position = 0;

	[[noreturn]] void fail(std::string_view problem) const
	{
		const auto line = 1 + std::ranges::count(text.substr(0, position), '\n');
		throw FormatError(std::format("The XML table has {} at line {}", problem, line));
	}

	bool starts_with(std::string_view part) const { return text.substr(position).starts_with(part); }
	void skip_blanks() { position = std::min(text.find_first_not_of(blanks, position), text.size()); }

	void skip_until(std::string_view end)
	{
		const std::size_t found = text.find(end, position);
		if (found == std::string_view::npos) fail(std::format("no \"{}\"", end));
		position = found + end.size();
	}

	// blanks, comments, and what only is for other programs
	void skip_unread()
	{
		while (true)
		{
			skip_blanks();
			if (starts_with("<!--")) skip_until("-->");
			else if (starts_with("<?")) skip_until("?>");
			else return;
		}
	}

	std::string read_name()
	{
		const std::size_t end = std::min(text.find_first_of(" \t\r\n=/><\"'", position), text.size());
		if (end == position) fail("no name");
		return std::string(text.substr(std::exchange(position, end), end - position));
	}

	static std::string unescape(std::string_view stored)
	{
		constexpr std::array<std::pair<std::string_view, char>, 5> names{{{"&amp;", '&'}, {"&lt;", '<'}, {"&gt;", '>'}, {"&quot;", '"'}, {"&apos;", '\''}}};
		std::string result;
		while (!stored.empty())
		{
			const auto name = std::ranges::find_if(names, [&](const auto& candidate) { return stored.starts_with(candidate.first); });
			result += name != names.end() ? name->second : stored[0];
			stored.remove_prefix(name != names.end() ? name->first.size() : 1);
		}
		return result;
	}

	void read_attribute(DdfValue& block)
	{
		DdfEntry& entry = block.entries.emplace_back();
		entry.name = read_name();
		skip_blanks();
		if (!starts_with("=")) fail("an attribute without a value");
		position++;
		skip_blanks();
		if (!starts_with("\"") && !starts_with("'")) fail("an attribute without quotes");
		const char quote = text[position++];
		const std::size_t end = text.find(quote, position);
		if (end == std::string_view::npos) fail("a text without an end");
		entry.value.text = unescape(text.substr(position, end - position));
		position = end + 1;
	}

	DdfEntry read_element(uint32_t depth)
	{
		if (depth > max_depth) fail("too many elements within each other");
		if (!starts_with("<")) fail("something else than an element");
		position++;
		DdfEntry element{.name = read_name(), .value = {.kind = DdfValue::Kind::Block}};
		while (true)
		{
			skip_blanks();
			if (starts_with("/>"))
			{
				position += 2;
				return element;
			}
			if (starts_with(">")) break;
			read_attribute(element.value);
		}
		position++;
		std::string content;
		while (true)
		{
			const std::size_t end = text.find('<', position);
			if (end == std::string_view::npos) fail(std::format("no end of \"{}\"", element.name));
			content += text.substr(position, end - position);
			position = end;
			if (starts_with("<!--")) skip_until("-->");
			else if (starts_with("</")) break;
			else element.value.entries.push_back(read_element(depth + 1));
		}
		position += 2;
		if (const std::string name = read_name(); name != element.name) fail(std::format("\"{}\" that ends as \"{}\"", element.name, name));
		skip_blanks();
		if (!starts_with(">")) fail("an end of an element without a bracket");
		position++;
		// what is around other elements only is there to be read by people
		const std::size_t first = content.find_first_not_of(blanks);
		if (element.value.entries.empty() && first != std::string::npos)
		{
			element.value.kind = DdfValue::Kind::Text;
			element.value.text = unescape(std::string_view(content).substr(first, content.find_last_not_of(blanks) + 1 - first));
		}
		return element;
	}
};
} // namespace

DdfValue read_xml(std::string_view text)
{
	return Reader(text).read();
}
} // namespace formats
