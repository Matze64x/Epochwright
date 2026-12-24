#include <array>
#include <cstdint>
#include <random>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "formats/byte_writer.hpp"
#include "formats/error.hpp"
#include "formats/implode.hpp"
#include "formats/temporary_file.hpp"
#include "formats/zip.hpp"

namespace
{
struct TestEntry
{
	std::string name;
	std::vector<std::byte> stored;
	std::size_t byte_size = 0;
	std::size_t method = 0;
	std::size_t flags = 0;
	std::size_t checksum = 0;
};

constexpr std::array<uint8_t, 15> deflated{0x73, 0xf4, 0x74, 0x44, 0x40, 0x85, 0xc4, 0xbc, 0x14, 0x85, 0xdc, 0xfc, 0xa2, 0x54, 0x00};
constexpr std::string_view deflated_text = "AIAIAIAIAIAIA and more";
constexpr std::size_t deflated_checksum = 0x817c9033;

TestEntry make_stored(std::string name)
{
	return TestEntry{.name = std::move(name), .stored = to_bytes("stored as is"), .byte_size = 12, .checksum = 0xe0bb24ac};
}

TestEntry make_deflated(std::string name)
{
	const std::span<const std::byte> data = std::as_bytes(std::span(deflated));
	return TestEntry{.name = std::move(name), .stored = {data.begin(), data.end()}, .byte_size = deflated_text.size(), .method = 8, .checksum = deflated_checksum};
}

// what an entry's own header and the directory have in common
void append_description(std::vector<std::byte>& archive, const TestEntry& entry)
{
	append_u16(archive, 20);
	append_u16(archive, entry.flags);
	append_u16(archive, entry.method);
	append_u32(archive, 0);
	append_u32(archive, entry.checksum);
	append_u32(archive, entry.stored.size());
	append_u32(archive, entry.byte_size);
	append_u16(archive, entry.name.size());
}

std::vector<std::byte> make_archive(const std::vector<TestEntry>& entries, std::string_view comment = "")
{
	std::vector<std::byte> archive;
	std::vector<std::byte> directory;
	for (const TestEntry& entry : entries)
	{
		append_u32(directory, 0x02014b50);
		append_u16(directory, 20);
		append_description(directory, entry);
		append_u16(directory, 0);
		append_u16(directory, 0);
		append_u32(directory, 0);
		append_u32(directory, 0);
		append_u32(directory, archive.size());
		append(directory, to_bytes(entry.name));

		append_u32(archive, 0x04034b50);
		append_description(archive, entry);
		// only an entry's own header has this
		append_u16(archive, 4);
		append(archive, to_bytes(entry.name));
		append_u32(archive, 0xffffffff);
		append(archive, entry.stored);
	}
	const std::size_t directory_offset = archive.size();
	append(archive, directory);
	append_u32(archive, 0x06054b50);
	append_u32(archive, 0);
	append_u16(archive, entries.size());
	append_u16(archive, entries.size());
	append_u32(archive, directory.size());
	append_u32(archive, directory_offset);
	append_u16(archive, comment.size());
	append(archive, to_bytes(comment));
	return archive;
}

std::vector<std::byte> read(const formats::ZipArchive& archive, std::string_view name)
{
	const formats::ZipArchive::Entry* const entry = archive.find(name);
	REQUIRE(entry);
	return archive.read(*entry);
}
} // namespace

TEST_CASE("a ZIP archive reads stored and deflated entries, and skips directories")
{
	const TemporaryFile file(make_archive({TestEntry{.name = "db/"}, make_stored("db/Units\\a.ddf"), make_deflated("b.txt")}));
	const formats::ZipArchive archive(file.get_path());
	REQUIRE(archive.get_entries().size() == 2);
	CHECK(archive.get_entries()[0].name == "db/Units/a.ddf");
	CHECK(read(archive, "DB\\units/A.ddf") == to_bytes("stored as is"));
	CHECK(read(archive, "b.txt") == to_bytes(deflated_text));
	CHECK(archive.find("a.ddf") == nullptr);
}

TEST_CASE("a ZIP archive can have a comment, and no entries")
{
	const TemporaryFile file(make_archive({}, "a comment"));
	CHECK(formats::ZipArchive(file.get_path()).get_entries().empty());
}

TEST_CASE("another file adds entries to a ZIP archive and replaces some")
{
	const TemporaryFile original(make_archive({make_stored("a.txt"), make_stored("b.txt")}));
	const TemporaryFile patch(make_archive({make_deflated("B.txt"), make_deflated("c.txt")}));
	formats::ZipArchive archive(original.get_path());
	archive.add(patch.get_path());
	CHECK(archive.get_entries().size() == 3);
	CHECK(read(archive, "a.txt") == to_bytes("stored as is"));
	CHECK(read(archive, "b.txt") == to_bytes(deflated_text));
	CHECK(read(archive, "c.txt") == to_bytes(deflated_text));
}

TEST_CASE("a ZIP archive rejects what it can't read")
{
	const auto open = [](const std::vector<std::byte>& data)
	{
		const TemporaryFile file(data);
		const formats::ZipArchive archive(file.get_path());
		for (const formats::ZipArchive::Entry& entry : archive.get_entries()) archive.read(entry);
	};
	TestEntry entry = make_deflated("a");
	CHECK_NOTHROW(open(make_archive({entry})));
	entry.flags = 1;
	CHECK_THROWS_AS(open(make_archive({entry})), formats::FormatError);
	entry = make_deflated("a");
	entry.method = 9;
	CHECK_THROWS_AS(open(make_archive({entry})), formats::FormatError);
	entry = make_deflated("a");
	entry.checksum++;
	CHECK_THROWS_AS(open(make_archive({entry})), formats::FormatError);
	entry = make_stored("a");
	entry.byte_size++;
	CHECK_THROWS_AS(open(make_archive({entry})), formats::FormatError);
	CHECK_THROWS_AS(open({}), formats::FormatError);
	CHECK_THROWS_AS(formats::ZipArchive(std::filesystem::temp_directory_path() / "engine_no_such_archive"), std::runtime_error);
}

// mostly for the sanitizers: whatever the damage, only a FormatError may come out
TEST_CASE("a damaged ZIP archive is read or rejected, but nothing else happens")
{
	const std::vector<std::byte> valid = make_archive({make_stored("a.txt"), make_deflated("b.txt")}, "comment");
	const TemporaryFile file(valid);
	const auto read_everything = [&]
	{
		try
		{
			const formats::ZipArchive archive(file.get_path());
			for (const formats::ZipArchive::Entry& entry : archive.get_entries()) archive.read(entry);
		}
		catch (const formats::FormatError&)
		{
		}
	};
	for (std::size_t size = 0; size < valid.size(); size++)
	{
		file.write(std::span(valid).first(size));
		CHECK_NOTHROW(read_everything());
	}
	std::mt19937 random(1);
	for (int i = 0; i < 3000; i++)
	{
		std::vector<std::byte> damaged = valid;
		for (uint32_t j = 0; j <= random() % 3; j++) damaged[random() % damaged.size()] = std::byte(random() & 0xff);
		file.write(damaged);
		CHECK_NOTHROW(read_everything());
	}
}
