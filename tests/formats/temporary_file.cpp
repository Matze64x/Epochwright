#include "formats/temporary_file.hpp"

#include <format>
#include <fstream>
#include <random>
#include <system_error>

TemporaryFile::TemporaryFile(std::span<const std::byte> data) : path(std::filesystem::temp_directory_path() / std::format("engine_test_{:08x}{:08x}", std::random_device()(), std::random_device()()))
{
	write(data);
}

TemporaryFile::~TemporaryFile()
{
	std::error_code error;
	std::filesystem::remove(path, error);
}

void TemporaryFile::write(std::span<const std::byte> data) const
{
	std::ofstream file(path, std::ios::binary | std::ios::trunc);
	file.write(reinterpret_cast<const char*>(data.data()), std::streamsize(data.size()));
}
