#include "app/console.hpp"

#ifdef _WIN32
#include <cstdio>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

namespace app
{
void attach_console()
{
#ifdef _WIN32
	const auto is_missing = [](DWORD id)
	{
		HANDLE const handle = GetStdHandle(id);
		return handle == nullptr || handle == INVALID_HANDLE_VALUE;
	};
	const bool has_no_output = is_missing(STD_OUTPUT_HANDLE);
	const bool has_no_error_output = is_missing(STD_ERROR_HANDLE);
	if ((!has_no_output && !has_no_error_output) || !AttachConsole(ATTACH_PARENT_PROCESS)) return;
	FILE* file = nullptr;
	if (has_no_output) freopen_s(&file, "CONOUT$", "w", stdout);
	if (has_no_error_output) freopen_s(&file, "CONOUT$", "w", stderr);
#endif
}
} // namespace app
