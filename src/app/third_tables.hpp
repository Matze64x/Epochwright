#pragma once

#include <string_view>
#include <vector>

#include "formats/ddf.hpp"

namespace app
{
// The objects of one of the XML tables of Empire Earth III, with their lists as those of Empire Earth II have them, so that both can be read
// in the same way: abilities have their name before the block, and the parts and states of a look are lists.
std::vector<formats::DdfObject> read_third_table(std::string_view text);
} // namespace app
