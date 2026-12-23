// Only part of builds with sanitizers, for what the libraries in use need to work with them.
// Read by LeakSanitizer at startup. SDL leaves libdbus loaded on purpose (see SDL_HINT_SHUTDOWN_DBUS_ON_QUIT).
extern "C" const char* __lsan_default_suppressions();

extern "C" const char* __lsan_default_suppressions()
{
	return "leak:libdbus-1.so\n";
}
