#pragma once

#include <filesystem>

#include "sim/replay.hpp"

namespace app
{
// both throw a std::runtime_error if it fails
sim::Replay load_replay(const std::filesystem::path& path);
void save_replay(const sim::Replay& replay, const std::filesystem::path& path);
} // namespace app
