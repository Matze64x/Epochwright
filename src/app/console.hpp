#pragma once

namespace app
{
// On Windows, a program with a window doesn't use the console from which it was started. This lets it, unless its output goes
// somewhere else already.
void attach_console();
} // namespace app
