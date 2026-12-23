#pragma once

#include <string>

namespace formats
{
// Only the tables of the expansion have the paths of textures with their extension.
std::string remove_texture_extension(std::string path);
} // namespace formats
