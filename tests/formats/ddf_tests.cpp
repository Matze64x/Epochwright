#include <random>
#include <string>
#include <string_view>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "formats/ddf.hpp"
#include "formats/error.hpp"

namespace
{
constexpr std::string_view example = R"(// a comment
UnitType Stable
{
	parent = Building
	properties { SizeX = 2; Offset = -0.75 /* here as well */ }
	flags = ( Fortress | Tower )
	abilities = [
		LOS { range = 3 }
		Move
	]
	color = [50, 50 45]
	name = "a // name"
}
# another comment = {
SomethingElse { parent = A parent = B nothing = }
)";
} // namespace

TEST_CASE("a DDF table has objects with values, blocks and lists")
{
	const std::vector<formats::DdfObject> objects = formats::read_ddf(example);
	REQUIRE(objects.size() == 2);
	CHECK(objects[0].type == "UnitType");
	CHECK(objects[0].name == "Stable");
	const formats::DdfValue& stable = objects[0].value;
	REQUIRE(stable.entries.size() == 6);
	REQUIRE(stable.find("PARENT"));
	CHECK(stable.find("Parent")->text == "Building");
	CHECK(stable.find("nothing") == nullptr);
	const formats::DdfValue* const properties = stable.find("properties");
	REQUIRE(properties);
	CHECK(properties->find("SizeX")->get_number() == 2.0f);
	CHECK(properties->find("Offset")->get_number() == -0.75f);
	CHECK_THROWS_AS(stable.find("parent")->get_number(), formats::FormatError);
	REQUIRE(stable.find("flags")->items.size() == 2);
	CHECK(stable.find("flags")->items[1].text == "Tower");
	const formats::DdfValue* const abilities = stable.find("abilities");
	REQUIRE(abilities->items.size() == 2);
	CHECK(abilities->items[0].kind == formats::DdfValue::Kind::Block);
	CHECK(abilities->items[0].text == "LOS");
	CHECK(abilities->items[0].find("range")->get_number() == 3.0f);
	CHECK(abilities->items[1].text == "Move");
	CHECK(stable.find("color")->items.size() == 3);
	CHECK(stable.find("name")->text == "a // name");
	CHECK(objects[1].name.empty());
	// the last one counts
	CHECK(objects[1].value.find("parent")->text == "B");
	CHECK(objects[1].value.find("nothing")->text.empty());
}

TEST_CASE("a DDF table may lack its last bracket or have one too many")
{
	CHECK(formats::read_ddf("A B { c = 1").size() == 1);
	CHECK(formats::read_ddf("A B { c = 1 } } C D {}").size() == 2);
	CHECK(formats::read_ddf("").empty());
}

TEST_CASE("a DDF table rejects what it can't make sense of")
{
	for (const std::string_view text : {"A B c", "A = 1", "A { b = ] }", "A { b = \"c }", "A { b = [ c", "{ }"}) CHECK_THROWS_AS(formats::read_ddf(text), formats::FormatError);
	std::string deep = "A";
	for (int i = 0; i < 100000; i++) deep += " { b";
	CHECK_THROWS_AS(formats::read_ddf(deep), formats::FormatError);
}

TEST_CASE("a damaged DDF table is read or rejected, but nothing else happens")
{
	std::mt19937 random(1);
	for (int i = 0; i < 20000; i++)
	{
		std::string damaged(example);
		for (uint32_t j = 0; j <= random() % 4; j++) damaged[random() % damaged.size()] = "{}[]()=|\"/*;\n a"[random() % 15];
		const auto check = [&]
		{
			try
			{
				formats::read_ddf(damaged);
			}
			catch (const formats::FormatError&)
			{
			}
		};
		REQUIRE_NOTHROW(check());
	}
}
