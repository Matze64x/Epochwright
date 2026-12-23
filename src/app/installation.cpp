#include "app/installation.hpp"

#include <algorithm>
#include <array>
#include <string_view>
#include <system_error>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

namespace app
{
namespace
{
bool is_there(const std::filesystem::path& path)
{
	std::error_code error;
	return std::filesystem::exists(path, error);
}

#ifdef _WIN32
std::optional<std::wstring> read_registry_string(HKEY key, const std::wstring& sub_key, const wchar_t* name)
{
	DWORD size = 0;
	if (RegGetValueW(key, sub_key.c_str(), name, RRF_RT_REG_SZ, nullptr, nullptr, &size) != ERROR_SUCCESS) return std::nullopt;
	std::wstring value(size / sizeof(wchar_t), L'\0');
	if (RegGetValueW(key, sub_key.c_str(), name, RRF_RT_REG_SZ, nullptr, value.data(), &size) != ERROR_SUCCESS) return std::nullopt;
	// the size includes the terminator
	value.resize(value.find(L'\0') == std::wstring::npos ? value.size() : value.find(L'\0'));
	return value;
}

// the directories that are registered below the key, one per sub key
void add_registered_directories(std::vector<std::filesystem::path>& places, HKEY root, const wchar_t* path, REGSAM view, const wchar_t* name_value, const wchar_t* directory_value)
{
	HKEY key = nullptr;
	if (RegOpenKeyExW(root, path, 0, KEY_READ | view, &key) != ERROR_SUCCESS) return;
	std::array<wchar_t, 256> sub_key{};
	for (DWORD i = 0;; i++)
	{
		DWORD length = DWORD(sub_key.size());
		if (RegEnumKeyExW(key, i, sub_key.data(), &length, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
		const std::optional<std::wstring> name = read_registry_string(key, sub_key.data(), name_value);
		if (!name || !name->contains(L"Empire Earth")) continue;
		const std::optional<std::wstring> directory = read_registry_string(key, sub_key.data(), directory_value);
		if (directory && !directory->empty()) places.emplace_back(*directory);
	}
	RegCloseKey(key);
}

void add_registered_places(std::vector<std::filesystem::path>& places)
{
	add_registered_directories(places, HKEY_LOCAL_MACHINE, L"SOFTWARE\\GOG.com\\Games", KEY_WOW64_32KEY, L"gameName", L"path");
	constexpr const wchar_t* uninstall_path = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall";
	for (HKEY const root : {HKEY_LOCAL_MACHINE, HKEY_CURRENT_USER})
	{
		for (const REGSAM view : {KEY_WOW64_32KEY, KEY_WOW64_64KEY}) add_registered_directories(places, root, uninstall_path, view, L"DisplayName", L"InstallLocation");
	}
}
#endif
} // namespace

std::expected<std::filesystem::path, std::string> find_game_in(const std::filesystem::path& chosen)
{
	if (chosen.empty() || !is_there(chosen)) return std::unexpected("This folder doesn't exist.");
	bool has_expansion = false;
	bool has_unpacked_game = false;
	// a trailing separator would hide the parent
	const std::filesystem::path directory = chosen.has_filename() ? chosen : chosen.parent_path();
	for (const std::filesystem::path& candidate : {directory, directory / "Empire Earth", directory.parent_path()})
	{
		if (candidate.empty() || !is_there(candidate / "Data" / "data.ssa")) continue;
		// both games have the same files, except for the program
		if (is_there(candidate / "EE-AOC.exe") && !is_there(candidate / "Empire Earth.exe")) has_expansion = true;
		else if (!is_there(candidate / "Language.dll")) has_unpacked_game = true;
		else return candidate;
	}
	if (has_expansion) return std::unexpected("This is the expansion, The Art of Conquest. Choose the folder of Empire Earth itself.");
	if (has_unpacked_game) return std::unexpected("This copy of Empire Earth is incomplete: Language.dll is missing.");
	return std::unexpected("Empire Earth isn't in this folder. It is the one that contains \"Empire Earth.exe\" and \"Data\".");
}

std::optional<std::filesystem::path> find_expansion(const std::filesystem::path& game_directory)
{
	const std::filesystem::path directory = game_directory.has_filename() ? game_directory : game_directory.parent_path();
	std::error_code error;
	const std::filesystem::path absolute = std::filesystem::absolute(directory, error);
	if (error) return std::nullopt;
	for (const std::filesystem::path& place : {absolute.parent_path(), absolute})
	{
		const std::filesystem::path expansion = place / "Empire Earth - The Art of Conquest";
		if (is_there(expansion / "Data" / "data.ssa") && is_there(expansion / "Language.dll")) return expansion;
	}
	return std::nullopt;
}

std::vector<std::filesystem::path> find_installations()
{
	std::vector<std::filesystem::path> places{".", "gamedata/Empire Earth"};
#ifdef _WIN32
	add_registered_places(places);
#endif
	for (const char* const place : {"C:/GOG Games/Empire Earth Gold", "C:/Program Files (x86)/GOG Galaxy/Games/Empire Earth Gold", "C:/Sierra/Empire Earth", "C:/Program Files (x86)/Sierra/Empire Earth"}) places.emplace_back(place);
	std::vector<std::filesystem::path> installations;
	for (const std::filesystem::path& place : places)
	{
		const std::expected<std::filesystem::path, std::string> game = find_game_in(place);
		if (!game) continue;
		std::error_code error;
		const std::filesystem::path path = std::filesystem::canonical(*game, error);
		if (!error && std::ranges::find(installations, path) == installations.end()) installations.push_back(path);
	}
	return installations;
}
} // namespace app
