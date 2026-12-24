#pragma once

#include <string_view>

#include "formats/ddf.hpp"

namespace formats
{
// The tables of the third game (see docs/formats/xml.md), as blocks like those of the second: the attributes of an element come first, then
// the elements in it. One that only has a text is that text. Returns the block of the outermost element.
DdfValue read_xml(std::string_view text);
} // namespace formats
