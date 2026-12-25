#include "app/crash_report.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <format>
#include <fstream>
#include <map>
#include <mutex>
#include <vector>

#include <SDL3/SDL.h>
#include <spdlog/spdlog.h>

#ifdef _WIN32
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <dbghelp.h>
#endif

#include "app/product.hpp"
#include "app/replay_file.hpp"

namespace app
{
namespace
{
constexpr std::size_t max_report_count = 10;
constexpr std::string_view untold_name = "untold";

struct State
{
	std::filesystem::path directory;
	std::filesystem::path log_path;
	std::mutex mutex;
	// guarded by the mutex
	std::map<std::string, std::string> context;
};

// null until it is started; exists until the end, as anything can crash until then
State* state = nullptr;

std::filesystem::path make_directory()
{
	std::string name;
	try
	{
		name = std::format("{:%Y-%m-%d %H.%M.%S}", std::chrono::floor<std::chrono::seconds>(std::chrono::current_zone()->to_local(std::chrono::system_clock::now())));
	}
	catch (const std::runtime_error&)
	{
		// Windows doesn't know the time zone
		name = std::format("{:%Y-%m-%d %H.%M.%S} UTC", std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now()));
	}
	const std::filesystem::path directory = state->directory / name;
	std::filesystem::create_directories(directory);
	return directory;
}

void write_text(const std::filesystem::path& directory, std::string_view reason, std::string_view details)
{
	std::ofstream file(directory / "report.txt");
	file << product_name << ' ' << product_version << "\n\n" << reason << "\n\n";
	file << "System: " << SDL_GetPlatform() << ", " << SDL_GetNumLogicalCPUCores() << " cores, " << SDL_GetSystemRAM() << " MB\n";
	// whoever has it may be what crashed
	if (const std::unique_lock lock(state->mutex, std::try_to_lock); lock)
	{
		for (const auto& [name, value] : state->context) file << name << ": " << value << (value.ends_with('\n') ? "" : "\n");
	}
	file << details << '\n';
}

void copy_log(const std::filesystem::path& directory)
{
	std::error_code error;
	std::filesystem::copy_file(state->log_path, directory / "log.txt", std::filesystem::copy_options::overwrite_existing, error);
}

void remove_old_reports()
{
	std::vector<std::filesystem::path> reports;
	std::error_code error;
	for (std::filesystem::directory_iterator entry(state->directory, error); !error && entry != std::filesystem::directory_iterator(); entry.increment(error))
	{
		// nothing else that somebody may have put there
		if (std::filesystem::exists(entry->path() / "report.txt", error)) reports.push_back(entry->path());
	}
	// their names are the time
	std::ranges::sort(reports, std::greater());
	for (std::size_t i = max_report_count; i < reports.size(); i++)
	{
		for (const char* const name : {"report.txt", "log.txt", "memory.dmp", "game.save"}) std::filesystem::remove(reports[i] / name, error);
		// only if it is empty now
		std::filesystem::remove(reports[i], error);
	}
}

#ifdef _WIN32
std::string describe_address(HANDLE process, DWORD64 address)
{
	std::string text;
	HMODULE module = nullptr;
	std::array<char, MAX_PATH> path{};
	if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCSTR>(address), &module) && GetModuleFileNameA(module, path.data(), DWORD(path.size())) > 0)
	{
		const std::string_view name(path.data());
		text = std::format("{}+0x{:x}", name.substr(name.find_last_of('\\') + 1), address - reinterpret_cast<DWORD64>(module));
	}
	else text = std::format("0x{:x}", address);
	alignas(SYMBOL_INFO) std::array<char, sizeof(SYMBOL_INFO) + 512> buffer{};
	SYMBOL_INFO& symbol = *reinterpret_cast<SYMBOL_INFO*>(buffer.data());
	symbol.SizeOfStruct = sizeof(SYMBOL_INFO);
	symbol.MaxNameLen = 511;
	DWORD64 offset = 0;
	if (SymFromAddr(process, address, &offset, &symbol)) text += std::format(" {}", symbol.Name);
	return text;
}

// where the program was, from the innermost function on
std::string describe_stack(CONTEXT context)
{
	const HANDLE process = GetCurrentProcess();
	SymSetOptions(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS | SYMOPT_FAIL_CRITICAL_ERRORS);
	SymInitialize(process, nullptr, TRUE);
	// a function that isn't there was called; go on where that was
	if (context.Rip == 0 && context.Rsp != 0)
	{
		context.Rip = *reinterpret_cast<const DWORD64*>(context.Rsp);
		context.Rsp += sizeof(DWORD64);
	}
	STACKFRAME64 frame{};
	frame.AddrPC = {.Offset = context.Rip, .Segment = 0, .Mode = AddrModeFlat};
	frame.AddrFrame = {.Offset = context.Rbp, .Segment = 0, .Mode = AddrModeFlat};
	frame.AddrStack = {.Offset = context.Rsp, .Segment = 0, .Mode = AddrModeFlat};
	std::string text = "Functions:\n";
	constexpr int max_frame_count = 60;
	for (int i = 0; i < max_frame_count && StackWalk64(IMAGE_FILE_MACHINE_AMD64, process, GetCurrentThread(), &frame, &context, nullptr, SymFunctionTableAccess64, SymGetModuleBase64, nullptr) && frame.AddrPC.Offset != 0; i++) text += "  " + describe_address(process, frame.AddrPC.Offset) + '\n';
	return text;
}

void write_dump(const std::filesystem::path& directory, EXCEPTION_POINTERS* exception)
{
	const HANDLE file = CreateFileW((directory / "memory.dmp").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (file == INVALID_HANDLE_VALUE) return;
	MINIDUMP_EXCEPTION_INFORMATION information{.ThreadId = GetCurrentThreadId(), .ExceptionPointers = exception, .ClientPointers = FALSE};
	MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), file, MINIDUMP_TYPE(MiniDumpWithThreadInfo | MiniDumpWithIndirectlyReferencedMemory), exception ? &information : nullptr, nullptr, nullptr);
	CloseHandle(file);
}

// The program can't go on. Whatever fails here ends it as well, so the most important things come first.
void report_end(std::string_view reason, EXCEPTION_POINTERS* exception, const CONTEXT& context)
{
	// also if this crashes, or several threads do
	static std::atomic_flag is_reporting;
	if (!state || is_reporting.test_and_set()) return;
	try
	{
		const std::filesystem::path directory = make_directory();
		write_dump(directory, exception);
		std::ofstream(state->directory / untold_name) << directory.filename().string();
		copy_log(directory);
		write_text(directory, reason, "");
		write_text(directory, reason, describe_stack(context));
	}
	catch (...)
	{
	}
}

LONG WINAPI handle_exception(EXCEPTION_POINTERS* exception)
{
	const EXCEPTION_RECORD& record = *exception->ExceptionRecord;
	std::string reason = std::format("The program was ended by the error 0x{:08x} at 0x{:x}", uint32_t(record.ExceptionCode), reinterpret_cast<uintptr_t>(record.ExceptionAddress));
	if (record.ExceptionCode == EXCEPTION_ACCESS_VIOLATION && record.NumberParameters >= 2) reason += std::format(", {} 0x{:x}", record.ExceptionInformation[0] == 0 ? "reading" : record.ExceptionInformation[0] == 1 ? "writing" : "running", record.ExceptionInformation[1]);
	report_end(reason, exception, *exception->ContextRecord);
	return EXCEPTION_EXECUTE_HANDLER;
}

// such as after an exception that nobody has caught
void handle_abort(int)
{
	CONTEXT context{};
	RtlCaptureContext(&context);
	report_end("The program has given up", nullptr, context);
	std::_Exit(EXIT_FAILURE);
}
#endif
} // namespace

void start_crash_reports(const std::filesystem::path& directory, const std::filesystem::path& log_path)
{
	if (state) return;
	state = new State{.directory = directory, .log_path = log_path, .mutex = {}, .context = {}};
	remove_old_reports();
#ifdef _WIN32
	SetUnhandledExceptionFilter(handle_exception);
	std::signal(SIGABRT, handle_abort);
	// so that there is some room left to report that the stack is full
	ULONG reserved_size = 65536;
	SetThreadStackGuarantee(&reserved_size);
#endif
}

void set_crash_context(const std::string& name, const std::string& value)
{
	if (!state) return;
	const std::lock_guard lock(state->mutex);
	if (value.empty()) state->context.erase(name);
	else state->context[name] = value;
}

std::optional<std::filesystem::path> write_crash_report(std::string_view reason, std::string_view details, const sim::Replay* game)
{
	if (!state) return std::nullopt;
	try
	{
		const std::filesystem::path directory = make_directory();
		write_text(directory, reason, details);
		spdlog::default_logger()->flush();
		copy_log(directory);
		if (game) save_replay(*game, directory / "game.save");
#ifdef _WIN32
		write_dump(directory, nullptr);
#endif
		return directory;
	}
	catch (const std::exception& e)
	{
		spdlog::error("There is no report: {}", e.what());
		return std::nullopt;
	}
}

void open_directory(const std::filesystem::path& directory)
{
#ifdef _WIN32
	const std::string address = directory.string();
#else
	const std::string address = "file://" + std::filesystem::absolute(directory).string();
#endif
	if (!SDL_OpenURL(address.c_str())) spdlog::warn("{} can't be shown: {}", directory.string(), SDL_GetError());
}

std::optional<std::filesystem::path> take_untold_crash(const std::filesystem::path& directory)
{
	const std::filesystem::path path = directory / untold_name;
	std::string name;
	std::getline(std::ifstream(path), name);
	std::error_code error;
	std::filesystem::remove(path, error);
	if (name.empty() || !std::filesystem::exists(directory / name / "report.txt", error)) return std::nullopt;
	return directory / name;
}
} // namespace app
