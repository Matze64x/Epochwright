#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <bcrypt.h>
#include <winhttp.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <fstream>
#include <memory>
#include <optional>
#include <vector>

#include "update/manifest.hpp"
#include "update/system.hpp"

namespace update
{
namespace
{
constexpr std::size_t number_size = 32;
constexpr int timeout_ms = 15000;

struct AlgorithmCloser
{
	void operator()(void* handle) const { BCryptCloseAlgorithmProvider(handle, 0); }
};
struct KeyCloser
{
	void operator()(void* handle) const { BCryptDestroyKey(handle); }
};
struct HashCloser
{
	void operator()(void* handle) const { BCryptDestroyHash(handle); }
};
using Algorithm = std::unique_ptr<void, AlgorithmCloser>;
using Key = std::unique_ptr<void, KeyCloser>;
using Hash = std::unique_ptr<void, HashCloser>;

Algorithm open_algorithm(const wchar_t* name)
{
	BCRYPT_ALG_HANDLE handle = nullptr;
	if (!BCRYPT_SUCCESS(BCryptOpenAlgorithmProvider(&handle, name, nullptr, 0))) throw UpdateError("The system's cryptography can't be used");
	return Algorithm(handle);
}

class Sha256
{
public:
	Sha256() : algorithm(open_algorithm(BCRYPT_SHA256_ALGORITHM))
	{
		BCRYPT_HASH_HANDLE handle = nullptr;
		if (!BCRYPT_SUCCESS(BCryptCreateHash(algorithm.get(), &handle, nullptr, 0, nullptr, 0, 0))) throw UpdateError("The system's cryptography can't be used");
		hash.reset(handle);
	}

	void add(const void* data, std::size_t byte_size)
	{
		if (!BCRYPT_SUCCESS(BCryptHashData(hash.get(), static_cast<PUCHAR>(const_cast<void*>(data)), ULONG(byte_size), 0))) throw UpdateError("The system's cryptography can't be used");
	}

	std::array<uint8_t, number_size> finish()
	{
		std::array<uint8_t, number_size> result{};
		if (!BCRYPT_SUCCESS(BCryptFinishHash(hash.get(), result.data(), ULONG(result.size()), 0))) throw UpdateError("The system's cryptography can't be used");
		return result;
	}

private:
	Algorithm algorithm;
	Hash hash;
};

std::optional<std::array<uint8_t, 2 * number_size>> parse_numbers(std::string_view text)
{
	std::array<uint8_t, 2 * number_size> numbers{};
	if (text.size() != numbers.size() * 2) return std::nullopt;
	for (std::size_t i = 0; i < text.size(); i++)
	{
		const std::size_t digit = std::string_view("0123456789abcdef").find(text[i]);
		if (digit == std::string_view::npos) return std::nullopt;
		numbers[i / 2] = uint8_t(numbers[i / 2] << 4 | digit);
	}
	return numbers;
}

std::wstring to_wide(std::string_view text)
{
	std::wstring result(std::size_t(MultiByteToWideChar(CP_UTF8, 0, text.data(), int(text.size()), nullptr, 0)), L'\0');
	MultiByteToWideChar(CP_UTF8, 0, text.data(), int(text.size()), result.data(), int(result.size()));
	return result;
}

// closed once, by whoever comes first: its owner, or another thread to end what is going on
class InternetHandle
{
public:
	explicit InternetHandle(HINTERNET handle) : handle(handle)
	{
		if (!handle) throw UpdateError("The server can't be reached (error " + std::to_string(GetLastError()) + ")");
	}
	~InternetHandle() { close(); }
	InternetHandle(const InternetHandle&) = delete;
	InternetHandle& operator=(const InternetHandle&) = delete;

	HINTERNET get() const { return handle.load(); }
	void close()
	{
		if (const HINTERNET old_handle = handle.exchange(nullptr)) WinHttpCloseHandle(old_handle);
	}

private:
	std::atomic<HINTERNET> handle;
};

std::filesystem::path get_program_path()
{
	std::wstring path(32768, L'\0');
	path.resize(GetModuleFileNameW(nullptr, path.data(), DWORD(path.size())));
	return path;
}
} // namespace

bool is_signed(std::string_view data, std::string_view signature, std::string_view public_key)
{
	const std::optional<std::array<uint8_t, 2 * number_size>> signature_numbers = parse_numbers(signature);
	const std::optional<std::array<uint8_t, 2 * number_size>> key_numbers = parse_numbers(public_key);
	if (!signature_numbers || !key_numbers) return false;

	const BCRYPT_ECCKEY_BLOB header{.dwMagic = BCRYPT_ECDSA_PUBLIC_P256_MAGIC, .cbKey = ULONG(number_size)};
	std::array<uint8_t, sizeof(header) + 2 * number_size> blob{};
	std::memcpy(blob.data(), &header, sizeof(header));
	std::ranges::copy(*key_numbers, blob.begin() + sizeof(header));
	const Algorithm algorithm = open_algorithm(BCRYPT_ECDSA_P256_ALGORITHM);
	BCRYPT_KEY_HANDLE key_handle = nullptr;
	if (!BCRYPT_SUCCESS(BCryptImportKeyPair(algorithm.get(), nullptr, BCRYPT_ECCPUBLIC_BLOB, &key_handle, blob.data(), ULONG(blob.size()), 0))) return false;
	const Key key(key_handle);

	Sha256 sha256;
	sha256.add(data.data(), data.size());
	std::array<uint8_t, number_size> hash = sha256.finish();
	std::array<uint8_t, 2 * number_size> numbers = *signature_numbers;
	return BCRYPT_SUCCESS(BCryptVerifySignature(key.get(), nullptr, hash.data(), ULONG(hash.size()), numbers.data(), ULONG(numbers.size()), 0));
}

std::string get_sha256(const std::filesystem::path& path)
{
	std::ifstream file(path, std::ios::binary);
	if (!file) throw UpdateError("The update can't be read");
	Sha256 sha256;
	std::vector<char> buffer(std::size_t(1) << 16);
	while (file)
	{
		file.read(buffer.data(), std::streamsize(buffer.size()));
		if (file.gcount() > 0) sha256.add(buffer.data(), std::size_t(file.gcount()));
	}
	if (!file.eof()) throw UpdateError("The update can't be read");
	std::string text;
	for (const uint8_t byte : sha256.finish())
	{
		text += "0123456789abcdef"[byte >> 4];
		text += "0123456789abcdef"[byte & 15];
	}
	return text;
}

void download(const std::string& url, uint64_t max_byte_size, const std::function<void(std::span<const std::byte>)>& receive, const std::stop_token& stop)
{
	const std::wstring wide_url = to_wide(url);
	URL_COMPONENTS parts{.dwStructSize = sizeof(parts)};
	parts.dwSchemeLength = parts.dwHostNameLength = parts.dwUrlPathLength = parts.dwExtraInfoLength = DWORD(-1);
	if (!WinHttpCrackUrl(wide_url.c_str(), 0, 0, &parts)) throw UpdateError("The address of the updates is invalid");
	const std::wstring host(parts.lpszHostName, parts.dwHostNameLength);
	const std::wstring path = std::wstring(parts.lpszUrlPath, parts.dwUrlPathLength) + std::wstring(parts.lpszExtraInfo, parts.dwExtraInfoLength);

	// It follows redirections, but never from https to http. It says nothing about the computer or the user.
	InternetHandle session(WinHttpOpen(L"game-updater", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0));
	WinHttpSetTimeouts(session.get(), timeout_ms, timeout_ms, timeout_ms, timeout_ms);
	InternetHandle connection(WinHttpConnect(session.get(), host.c_str(), parts.nPort, 0));
	InternetHandle request(WinHttpOpenRequest(connection.get(), L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, parts.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0));
	// the calls below wait, and this ends them
	const std::stop_callback on_stop(stop, [&] { request.close(); });
	const auto check = [&](BOOL has_succeeded)
	{
		const DWORD error = GetLastError();
		if (stop.stop_requested()) throw UpdateError("The update was stopped");
		if (!has_succeeded) throw UpdateError("The server can't be reached (error " + std::to_string(error) + ")");
	};
	check(WinHttpSendRequest(request.get(), WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0));
	check(WinHttpReceiveResponse(request.get(), nullptr));
	DWORD status = 0;
	DWORD status_size = sizeof(status);
	check(WinHttpQueryHeaders(request.get(), WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &status_size, WINHTTP_NO_HEADER_INDEX));
	if (status != HTTP_STATUS_OK) throw UpdateError("The server answers with status " + std::to_string(status));

	std::vector<std::byte> buffer(std::size_t(1) << 16);
	uint64_t byte_size = 0;
	while (true)
	{
		DWORD count = 0;
		check(WinHttpReadData(request.get(), buffer.data(), DWORD(buffer.size()), &count));
		if (count == 0) return;
		byte_size += count;
		if (byte_size > max_byte_size) throw UpdateError("The server sends more than expected");
		receive(std::span(buffer).first(count));
	}
}

bool is_installed()
{
	std::error_code error;
	return std::filesystem::exists(get_program_path().parent_path() / "unins000.exe", error);
}

bool register_running_program(std::string_view product)
{
	// the installer (cmake/installer.iss.in) uses the same names
	const std::wstring prefix = L"Local\\" + to_wide(product);
	// both are closed by the end of the process
	CreateMutexW(nullptr, FALSE, (prefix + L"-running").c_str());
	const HANDLE installing = OpenMutexW(SYNCHRONIZE, FALSE, (prefix + L"-installing").c_str());
	if (!installing) return true;
	CloseHandle(installing);
	return false;
}

bool start_installer(const std::filesystem::path& path, bool starts_program_again)
{
	// it would be ended halfway
	if (GetSystemMetrics(SM_SHUTTINGDOWN)) return false;
	// with its progress, but without questions
	std::wstring command = L"\"" + path.wstring() + L"\" /SILENT /SUPPRESSMSGBOXES /NORESTART /NOCLOSEAPPLICATIONS /UPDATE=1";
	if (starts_program_again) command += L" /RESTARTPROGRAM=1";
	STARTUPINFOW startup{.cb = sizeof(startup)};
	PROCESS_INFORMATION process{};
	if (!CreateProcessW(path.c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr, path.parent_path().c_str(), &startup, &process)) return false;
	CloseHandle(process.hThread);
	CloseHandle(process.hProcess);
	return true;
}
} // namespace update
