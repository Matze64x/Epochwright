#include "music/piece.hpp"

#include <cstddef>
#include <exception>
#include <fstream>
#include <iterator>
#include <span>
#include <stdexcept>
#include <utility>

namespace music
{
namespace
{
std::vector<std::byte> read_file(const std::filesystem::path& path)
{
	std::ifstream file(path, std::ios::binary | std::ios::ate);
	if (!file) throw std::runtime_error("Failed to open " + path.string());
	std::vector<std::byte> data(std::size_t(file.tellg()));
	file.seekg(0);
	file.read(reinterpret_cast<char*>(data.data()), std::streamsize(data.size()));
	if (!file) throw std::runtime_error("Failed to read " + path.string());
	return data;
}
} // namespace

std::shared_ptr<const formats::DlsCollection> load_system_instruments()
{
	const std::filesystem::path path = "C:/Windows/System32/drivers/gm.dls";
	std::error_code error;
	if (!std::filesystem::exists(path, error)) return nullptr;
	try
	{
		return std::make_shared<const formats::DlsCollection>(formats::read_dls(read_file(path)));
	}
	catch (const std::exception&)
	{
		// the music is fine without them
		return nullptr;
	}
}

Piece load_piece(const std::filesystem::path& directory, const formats::MusicEntry& entry, std::shared_ptr<const formats::DlsCollection> system_instruments)
{
	Piece piece;
	piece.segment = formats::read_music_segment(read_file(directory / (entry.segment_file + ".sgt")));
	piece.style = formats::read_music_style(read_file(directory / piece.segment.style_file));
	for (const std::string& file : piece.segment.dls_files) piece.collections.push_back(std::make_shared<const formats::DlsCollection>(formats::read_dls(read_file(directory / file))));
	if (system_instruments) piece.collections.push_back(std::move(system_instruments));
	piece.reverb = {.level = entry.reverb_level, .seconds = entry.reverb_ms / 1000.0f, .high_frequency_ratio = entry.high_frequency_ratio};
	return piece;
}
} // namespace music
