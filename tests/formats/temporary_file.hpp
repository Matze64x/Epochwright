#pragma once

#include <cstddef>
#include <filesystem>
#include <span>

// is deleted with the object
class TemporaryFile
{
public:
	explicit TemporaryFile(std::span<const std::byte> data);
	~TemporaryFile();
	TemporaryFile(const TemporaryFile&) = delete;
	TemporaryFile& operator=(const TemporaryFile&) = delete;

	void write(std::span<const std::byte> data) const;
	const std::filesystem::path& get_path() const { return path; }

private:
	std::filesystem::path path;
};
