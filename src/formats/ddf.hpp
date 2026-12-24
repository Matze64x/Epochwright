#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace formats
{
struct DdfEntry;

// a number, a word or a text; a list "[a b]" or combined flags "(a | b)"; or a block "{ name = value }", possibly with a type before it
struct DdfValue
{
	enum class Kind : uint8_t
	{
		Text,
		List,
		Block
	};

	Kind kind = Kind::Text;
	// the type of a block
	std::string text;
	// of a list
	std::vector<DdfValue> items;
	// of a block, in their order; a name can occur several times
	std::vector<DdfEntry> entries;

	// the last entry of a block with this name, regardless of case; nullptr if there is none
	const DdfValue* find(std::string_view name) const;
	// throws a FormatError if it isn't one
	float get_number() const;
};

struct DdfEntry
{
	std::string name;
	DdfValue value;
};

// something that a file defines
struct DdfObject
{
	std::string type;
	std::string name;
	// always a block
	DdfValue value;
};

// The tables of the second game (see docs/formats/ddf.md).
std::vector<DdfObject> read_ddf(std::string_view text);
// ignores the case of ASCII letters, as the game does for all names
bool is_same_name(std::string_view a, std::string_view b);
} // namespace formats
