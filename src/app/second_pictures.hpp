#pragma once

#include <string>
#include <string_view>

namespace app
{
// What Empire Earth II has for a picture of the first game's interface, as a name for SecondGameModels::load_sprite(). Other names stay
// as they are.
std::string find_second_picture(std::string_view name);
} // namespace app
