// Only part of builds with sanitizers, for what the libraries in use need to work with them.
#include <dlfcn.h>

// Read by LeakSanitizer at startup. SDL leaves libdbus loaded on purpose (see SDL_HINT_SHUTDOWN_DBUS_ON_QUIT).
extern "C" const char* __lsan_default_suppressions();

extern "C" const char* __lsan_default_suppressions()
{
	return "leak:libdbus-1.so\n";
}

namespace
{
// AddressSanitizer loads libraries on behalf of others, but only looks in its own directories, so Slang wouldn't find its
// optimizer. Once loaded, it is found by its name.
[[maybe_unused]] void* const slang_optimizer = dlopen(ENGINE_SLANG_OPTIMIZER_PATH, RTLD_NOW | RTLD_LOCAL);
} // namespace
