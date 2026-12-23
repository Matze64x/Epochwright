#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <random>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "formats/byte_writer.hpp"
#include "formats/error.hpp"
#include "formats/implode.hpp"
#include "formats/ssa.hpp"

namespace
{
struct TestEntry
{
	std::string name;
	std::vector<std::byte> stored;
};

std::vector<std::byte> make_archive(const std::vector<TestEntry>& entries)
{
	std::vector<std::byte> properties;
	append_u32(properties, 2);
	append_string(properties, "Author");
	append_string(properties, "Somebody");
	append_string(properties, "Empty");
	append_string(properties, "");

	std::size_t directory_byte_size = 0;
	for (const TestEntry& entry : entries) directory_byte_size += 4 + entry.name.size() + 1 + 12;
	std::size_t offset = 16 + directory_byte_size + properties.size();

	std::vector<std::byte> archive = to_bytes("rass");
	append_u32(archive, 1);
	append_u32(archive, 0);
	append_u32(archive, directory_byte_size);
	for (const TestEntry& entry : entries)
	{
		append_string(archive, entry.name);
		append_u32(archive, offset);
		append_u32(archive, offset + entry.stored.size() - 1);
		append_u32(archive, entry.stored.size());
		offset += entry.stored.size();
	}
	append(archive, properties);
	for (const TestEntry& entry : entries) append(archive, entry.stored);
	return archive;
}

std::vector<std::byte> pack(std::string_view text)
{
	std::vector<std::byte> packed = to_bytes("PK01");
	append_u32(packed, text.size());
	append_u32(packed, 0);
	append(packed, implode_literals(std::as_bytes(std::span(text))));
	return packed;
}

class TemporaryFile
{
public:
	explicit TemporaryFile(std::span<const std::byte> data) : path(std::filesystem::temp_directory_path() / std::format("engine_ssa_test_{:08x}{:08x}", std::random_device()(), std::random_device()()))
	{
		write(data);
	}
	~TemporaryFile()
	{
		std::error_code error;
		std::filesystem::remove(path, error);
	}
	TemporaryFile(const TemporaryFile&) = delete;
	TemporaryFile& operator=(const TemporaryFile&) = delete;

	void write(std::span<const std::byte> data) const
	{
		std::ofstream file(path, std::ios::binary | std::ios::trunc);
		file.write(reinterpret_cast<const char*>(data.data()), std::streamsize(data.size()));
	}
	const std::filesystem::path& get_path() const { return path; }

private:
	std::filesystem::path path;
};

const std::vector<TestEntry> test_entries{{"Textures\\Stone.txt", to_bytes("stored as is")}, {"packed.txt", pack("unpacked contents")}, {"caf\xe9", to_bytes("x")}};
} // namespace

TEST_CASE("an archive lists its entries and properties")
{
	const TemporaryFile file(make_archive(test_entries));
	const formats::SsaArchive archive(file.get_path());

	REQUIRE(archive.get_entries().size() == 3);
	CHECK(archive.get_entries()[0].name == "Textures/Stone.txt");
	CHECK(archive.get_entries()[0].byte_size == 12);
	CHECK(archive.get_entries()[2].name == "caf\xc3\xa9");
	REQUIRE(archive.get_properties().size() == 2);
	CHECK(archive.get_properties()[0].name == "Author");
	CHECK(archive.get_properties()[0].value == "Somebody");
	CHECK(archive.get_properties()[1].value.empty());
}

TEST_CASE("an archive reads stored and packed entries")
{
	const TemporaryFile file(make_archive(test_entries));
	const formats::SsaArchive archive(file.get_path());
	CHECK(archive.read(archive.get_entries()[0]) == to_bytes("stored as is"));
	CHECK(archive.read(archive.get_entries()[1]) == to_bytes("unpacked contents"));
}

TEST_CASE("an archive finds entries regardless of case and slashes")
{
	const TemporaryFile file(make_archive(test_entries));
	const formats::SsaArchive archive(file.get_path());
	CHECK(archive.find("textures/stone.TXT") == &archive.get_entries()[0]);
	CHECK(archive.find("TEXTURES\\stone.txt") == &archive.get_entries()[0]);
	CHECK(archive.find("stone.txt") == nullptr);
}

TEST_CASE("another file adds entries to an archive and replaces some")
{
	const TemporaryFile original(make_archive(test_entries));
	const TemporaryFile expansion(make_archive({{"new.txt", to_bytes("new")}, {"textures/stone.txt", pack("better stone")}}));
	formats::SsaArchive archive(original.get_path());
	archive.add(expansion.get_path());
	CHECK(archive.get_entries().size() == 4);
	const auto read = [&](std::string_view name)
	{
		const formats::SsaArchive::Entry* const entry = archive.find(name);
		REQUIRE(entry);
		return archive.read(*entry);
	};
	CHECK(read("Textures/Stone.txt") == to_bytes("better stone"));
	CHECK(read("packed.txt") == to_bytes("unpacked contents"));
	CHECK(read("new.txt") == to_bytes("new"));
}

TEST_CASE("an archive without entries is valid")
{
	const TemporaryFile file(make_archive({}));
	CHECK(formats::SsaArchive(file.get_path()).get_entries().empty());
}

TEST_CASE("an archive rejects duplicate names")
{
	const TemporaryFile file(make_archive({{"a.txt", to_bytes("1")}, {"A.TXT", to_bytes("2")}}));
	CHECK_THROWS_AS(formats::SsaArchive(file.get_path()), formats::FormatError);
}

TEST_CASE("a missing archive is reported")
{
	CHECK_THROWS_AS(formats::SsaArchive(std::filesystem::temp_directory_path() / "engine_no_such_archive"), std::runtime_error);
}

// mostly for the sanitizers: whatever the damage, only a FormatError may come out
TEST_CASE("a damaged archive is read or rejected, but nothing else happens")
{
	const std::vector<std::byte> valid = make_archive(test_entries);
	const TemporaryFile file(valid);
	const auto read_everything = [&]
	{
		try
		{
			const formats::SsaArchive archive(file.get_path());
			for (const formats::SsaArchive::Entry& entry : archive.get_entries()) archive.read(entry);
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
	for (int i = 0; i < 5000; i++)
	{
		std::vector<std::byte> damaged = valid;
		for (uint32_t j = 0; j <= random() % 3; j++) damaged[random() % damaged.size()] = std::byte(random() & 0xff);
		file.write(damaged);
		CHECK_NOTHROW(read_everything());
	}
}
