#include "app/replay_file.hpp"

#include <algorithm>
#include <cstddef>
#include <fstream>
#include <iterator>
#include <span>
#include <stdexcept>
#include <vector>

namespace app
{
sim::Replay load_replay(const std::filesystem::path& path)
{
	std::ifstream file(path, std::ios::binary);
	if (!file) throw std::runtime_error("Failed to open the replay " + path.string());
	const std::vector<char> data{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
	return sim::read_replay(std::as_bytes(std::span(data)));
}

void save_replay(const sim::Replay& replay, const std::filesystem::path& path)
{
	const std::vector<std::byte> data = sim::write_replay(replay);
	std::ofstream file(path, std::ios::binary);
	std::ranges::transform(data, std::ostreambuf_iterator<char>(file), [](std::byte value) { return char(value); });
	file.close();
	if (!file) throw std::runtime_error("Failed to write the replay to " + path.string());
}
} // namespace app
