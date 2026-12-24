#include <random>
#include <string>
#include <string_view>

#include <catch2/catch_test_macros.hpp>

#include "formats/error.hpp"
#include "formats/xml.hpp"

namespace
{
constexpr std::string_view example = R"(<?xml version="1.0"?>
<!-- a comment <root> -->
<root>
	<UnitType name = "Barracks" label='A &amp; "B"'>
		<cost><res>275</res><res> 5 </res></cost>
		<flags>
			<flag>Tower</flag> <!-- another one -->
		</flags>
		<empty></empty>
	</UnitType>
	<UnitModel name="Barracks" />
</root>
)";
} // namespace

TEST_CASE("an XML table becomes blocks with attributes and elements")
{
	const formats::DdfValue root = formats::read_xml(example);
	REQUIRE(root.entries.size() == 2);
	CHECK(root.entries[0].name == "UnitType");
	CHECK(root.entries[1].name == "UnitModel");
	const formats::DdfValue& type = root.entries[0].value;
	REQUIRE(type.entries.size() == 5);
	CHECK(type.find("name")->text == "Barracks");
	CHECK(type.find("label")->text == "A & \"B\"");
	const formats::DdfValue* const cost = type.find("cost");
	REQUIRE(cost);
	REQUIRE(cost->entries.size() == 2);
	CHECK(cost->entries[0].value.get_number() == 275.0f);
	CHECK(cost->entries[1].value.get_number() == 5.0f);
	CHECK(type.find("flags")->find("flag")->text == "Tower");
	CHECK(type.find("empty")->entries.empty());
	CHECK(formats::read_xml("\xef\xbb\xbf<root/>").entries.empty());
}

TEST_CASE("an XML table rejects what it can't make sense of")
{
	for (const std::string_view text : {"", "root", "<root>", "<root></other>", "<root a></root>", "<root a=b/>", "<root a=\"b/>", "<root/><root/>", "<!-- <root/>", "<root></root", "< root/>"})
	{
		INFO(text);
		CHECK_THROWS_AS(formats::read_xml(text), formats::FormatError);
	}
	std::string deep;
	for (int i = 0; i < 100000; i++) deep += "<a>";
	CHECK_THROWS_AS(formats::read_xml(deep), formats::FormatError);
}

TEST_CASE("a damaged XML table is read or rejected, but nothing else happens")
{
	std::mt19937 random(1);
	for (int i = 0; i < 10000; i++)
	{
		std::string damaged(example);
		for (uint32_t j = 0; j <= random() % 3; j++) damaged[random() % damaged.size()] = char(random() % 128);
		damaged.resize(random() % (damaged.size() + 1));
		try
		{
			formats::read_xml(damaged);
		}
		catch (const formats::FormatError&)
		{
		}
	}
	SUCCEED();
}
