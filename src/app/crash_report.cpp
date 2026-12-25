#include "app/crash_report.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdint>
#include <cstdlib>
#include <format>
#include <fstream>
#include <map>
#include <mutex>
#include <stdexcept>
#include <utility>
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
// Errors that were thrown, also those that somebody has caught. While one is caught, the stack still has what was there when it was thrown.
struct Throw
{
	DWORD thread = 0;
	// what was thrown; null if it was thrown again
	const void* object = nullptr;
	EXCEPTION_RECORD record{};
	CONTEXT context{};
	std::array<void*, 48> functions{};
	USHORT function_count = 0;
};

struct Throws
{
	SRWLOCK lock = SRWLOCK_INIT;
	// guarded by the lock; the newest one is before next
	std::array<Throw, 6> entries;
	std::size_t next = 0;
};
Throws throws;

// what a C++ exception is for Windows
constexpr DWORD thrown_error_code = 0xe06d7363;

// Called for every error before anybody can catch it, so it has to be fast and to leave everything else alone.
LONG WINAPI note_throw(EXCEPTION_POINTERS* exception)
{
	const EXCEPTION_RECORD& record = *exception->ExceptionRecord;
	if (record.ExceptionCode != thrown_error_code || !TryAcquireSRWLockExclusive(&throws.lock)) return EXCEPTION_CONTINUE_SEARCH;
	Throw& entry = throws.entries[throws.next++ % throws.entries.size()];
	entry.thread = GetCurrentThreadId();
	entry.object = record.NumberParameters >= 2 ? reinterpret_cast<const void*>(record.ExceptionInformation[1]) : nullptr;
	entry.record = record;
	entry.context = *exception->ContextRecord;
	entry.function_count = RtlCaptureStackBackTrace(0, DWORD(entry.functions.size()), entry.functions.data(), nullptr);
	ReleaseSRWLockExclusive(&throws.lock);
	return EXCEPTION_CONTINUE_SEARCH;
}

// from the newest to the oldest one; empty if somebody is just changing them
std::vector<Throw> get_throws()
{
	std::vector<Throw> found;
	if (!TryAcquireSRWLockShared(&throws.lock)) return found;
	const std::size_t count = std::min(throws.next, throws.entries.size());
	for (std::size_t i = 1; i <= count; i++) found.push_back(throws.entries[(throws.next - i) % throws.entries.size()]);
	ReleaseSRWLockShared(&throws.lock);
	return found;
}

void load_symbols()
{
	static bool is_loaded = false;
	if (std::exchange(is_loaded, true)) return;
	SymSetOptions(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS | SYMOPT_FAIL_CRITICAL_ERRORS | SYMOPT_LOAD_LINES);
	// only what is next to the program; the usual places may be on a server
	std::array<char, MAX_PATH> path{};
	GetModuleFileNameA(nullptr, path.data(), DWORD(path.size()) - 1);
	const std::string directory = std::filesystem::path(path.data()).parent_path().string();
	SymInitialize(GetCurrentProcess(), directory.c_str(), TRUE);
}

// scripts/read_crash.ps1 relies on "<file>+0x<offset>"
std::string describe_address(DWORD64 address, bool is_return_address)
{
	const HANDLE process = GetCurrentProcess();
	// where the call was, and not what comes after it
	if (is_return_address && address != 0) address--;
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
	IMAGEHLP_LINE64 line{.SizeOfStruct = sizeof(IMAGEHLP_LINE64)};
	DWORD column = 0;
	if (SymGetLineFromAddr64(process, address, &column, &line))
	{
		const std::string_view name(line.FileName);
		text += std::format(" ({}:{})", name.substr(name.find_last_of("\\/") + 1), line.LineNumber);
	}
	return text;
}

// where this thread was, from the innermost function on
std::string describe_stack(CONTEXT context)
{
	load_symbols();
	const HANDLE process = GetCurrentProcess();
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
	std::string text = "\nFunctions:\n";
	constexpr int max_frame_count = 60;
	for (int i = 0; i < max_frame_count && StackWalk64(IMAGE_FILE_MACHINE_AMD64, process, GetCurrentThread(), &frame, &context, nullptr, SymFunctionTableAccess64, SymGetModuleBase64, nullptr) && frame.AddrPC.Offset != 0; i++) text += "  " + describe_address(frame.AddrPC.Offset, i > 0) + '\n';
	return text;
}

// The errors of other threads are among them, which may have been handed on to this one.
std::string describe_throws(const std::vector<Throw>& all, const Throw* known)
{
	load_symbols();
	std::string text;
	for (const Throw& entry : all)
	{
		if (&entry == known) continue;
		text += std::format("\nAn earlier error, which may have been caught{}:\n", entry.thread == GetCurrentThreadId() ? "" : ", in another thread");
		for (USHORT i = 0; i < entry.function_count; i++) text += "  " + describe_address(reinterpret_cast<DWORD64>(entry.functions[i]), true) + '\n';
	}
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
		const std::string functions = describe_stack(context);
		write_text(directory, reason, functions);
		write_text(directory, reason, functions + describe_throws(get_throws(), nullptr));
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
	std::string reason = "The program has given up";
	try
	{
		if (const std::exception_ptr error = std::current_exception()) std::rethrow_exception(error);
	}
	catch (const std::exception& e)
	{
		reason += std::string(": ") + e.what();
	}
	catch (...)
	{
	}
	report_end(reason, nullptr, context);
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
	AddVectoredExceptionHandler(0, note_throw);
	// these would end the program without a word
	_set_purecall_handler([] { std::abort(); });
	_set_invalid_parameter_handler([](const wchar_t*, const wchar_t*, const wchar_t*, unsigned int, uintptr_t) { std::abort(); });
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

std::optional<std::filesystem::path> write_crash_report(const std::exception& error, std::string_view details, const sim::Replay* game)
{
	if (!state) return std::nullopt;
#ifdef _WIN32
	// before anything else is thrown
	std::vector<Throw> all = get_throws();
	const auto known = std::ranges::find_if(all, [object = dynamic_cast<const void*>(&error)](const Throw& entry) { return entry.object == object && entry.thread == GetCurrentThreadId(); });
#endif
	try
	{
		const std::filesystem::path directory = make_directory();
		std::string text(details);
#ifdef _WIN32
		if (known != all.end())
		{
			EXCEPTION_POINTERS pointers{.ExceptionRecord = &known->record, .ContextRecord = &known->context};
			write_dump(directory, &pointers);
			text += describe_stack(known->context);
		}
		else write_dump(directory, nullptr);
		text += describe_throws(all, known == all.end() ? nullptr : &*known);
#endif
		write_text(directory, error.what(), text);
		spdlog::default_logger()->flush();
		copy_log(directory);
		if (game) save_replay(*game, directory / "game.save");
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
