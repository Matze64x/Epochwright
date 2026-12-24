#include "app/third_tables.hpp"

#include <algorithm>
#include <array>
#include <span>
#include <utility>

#include "formats/xml.hpp"

namespace app
{
namespace
{
using formats::DdfEntry;
using formats::DdfValue;

bool is_one_of(std::string_view name, std::span<const std::string_view> names)
{
	return std::ranges::any_of(names, [&](std::string_view other) { return formats::is_same_name(name, other); });
}

void make_lists(DdfValue& value)
{
	// lists of blocks or texts, whose elements all have the same name
	constexpr std::array<std::string_view, 5> lists{"States", "TextKeys", "attacks", "attributes", "versus"};
	// lists of elements whose name is what counts
	constexpr std::array<std::string_view, 4> named_lists{"abilities", "garrisonTypes", "Childnames", "associatedTechs"};
	for (DdfEntry& entry : value.entries)
	{
		DdfValue& list = entry.value;
		make_lists(list);
		const bool has_names = is_one_of(entry.name, named_lists);
		if ((!has_names && !is_one_of(entry.name, lists)) || list.kind != DdfValue::Kind::Block) continue;
		for (DdfEntry& item : list.entries)
		{
			// how it is combined with that of the parent
			if (item.name.starts_with("MergeType") || item.name == "AttributeToMergeBy") continue;
			// a part of a look is either a text or an empty element
			if (has_names && item.value.kind == DdfValue::Kind::Block) item.value.text = item.name;
			list.items.push_back(std::move(item.value));
		}
		list.kind = DdfValue::Kind::List;
		list.entries.clear();
	}
}
} // namespace

std::vector<formats::DdfObject> read_third_table(std::string_view text)
{
	DdfValue root = formats::read_xml(text);
	make_lists(root);
	std::vector<formats::DdfObject> objects;
	for (DdfEntry& entry : root.entries)
	{
		if (entry.value.kind != DdfValue::Kind::Block) continue;
		const DdfValue* const name = entry.value.find("name");
		objects.push_back({.type = entry.name, .name = name ? name->text : "", .value = std::move(entry.value)});
	}
	return objects;
}
} // namespace app
