#pragma once

#include <stdexcept>

namespace formats
{
// Data that doesn't have the expected format, such as a damaged file. Every parser throws only this for bad data.
class FormatError : public std::runtime_error
{
public:
	using std::runtime_error::runtime_error;
};
} // namespace formats
