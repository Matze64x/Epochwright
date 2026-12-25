// Adds functions and lines to the report of a crash, which only has addresses if it is from an installed program:
//   crash_reader <report.txt> <file with the symbols of that version, epochwright.pdb>
// scripts/read_crash.ps1 finds the symbols.

#include <array>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <print>
#include <regex>
#include <string>

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <dbghelp.h>

int main(int argc, char** argv)
{
	if (argc != 3)
	{
		std::println(stderr, "Usage: crash_reader <report.txt> <symbols.pdb>");
		return EXIT_FAILURE;
	}
	std::ifstream report(argv[1]);
	if (!report)
	{
		std::println(stderr, "{} can't be read", argv[1]);
		return EXIT_FAILURE;
	}
	const std::filesystem::path symbols(argv[2]);
	const HANDLE process = GetCurrentProcess();
	// the program isn't there, so it is put at any address
	constexpr DWORD64 base = 0x140000000;
	SymSetOptions(SYMOPT_UNDNAME | SYMOPT_LOAD_LINES | SYMOPT_FAIL_CRITICAL_ERRORS);
	std::error_code error;
	const std::uintmax_t size = std::filesystem::file_size(symbols, error);
	if (error || !SymInitialize(process, symbols.parent_path().string().c_str(), FALSE) || SymLoadModuleEx(process, nullptr, symbols.string().c_str(), nullptr, base, DWORD(size), nullptr, 0) == 0)
	{
		std::println(stderr, "{} has no symbols that can be read", argv[2]);
		return EXIT_FAILURE;
	}
	const std::regex address(R"(^(  )?)" + symbols.stem().string() + R"(\.exe\+0x([0-9a-fA-F]{1,16})\b.*)", std::regex::icase);
	std::string text;
	while (std::getline(report, text))
	{
		std::smatch match;
		if (!std::regex_match(text, match, address))
		{
			std::println("{}", text);
			continue;
		}
		const DWORD64 place = base + std::stoull(match[2].str(), nullptr, 16);
		// functions that became a part of others come first
		const DWORD inline_count = SymAddrIncludeInlineTrace(process, place);
		DWORD inline_context = 0;
		DWORD frame_index = 0;
		const bool has_inline = inline_count > 0 && SymQueryInlineTrace(process, place, 0, place, place, &inline_context, &frame_index);
		alignas(SYMBOL_INFO) std::array<char, sizeof(SYMBOL_INFO) + 1024> buffer{};
		SYMBOL_INFO& symbol = *reinterpret_cast<SYMBOL_INFO*>(buffer.data());
		const auto print = [&](bool has_name, bool has_line, const IMAGEHLP_LINE64& line)
		{
			std::println("  {}{}", has_name ? symbol.Name : "?", has_line ? std::string(" (") + line.FileName + ":" + std::to_string(line.LineNumber) + ")" : std::string());
		};
		const auto prepare = [&]
		{
			buffer.fill(0);
			symbol.SizeOfStruct = sizeof(SYMBOL_INFO);
			symbol.MaxNameLen = 1023;
		};
		DWORD64 offset = 0;
		DWORD column = 0;
		for (DWORD i = 0; has_inline && i < inline_count; i++)
		{
			prepare();
			IMAGEHLP_LINE64 line{.SizeOfStruct = sizeof(IMAGEHLP_LINE64)};
			const bool has_name = SymFromInlineContext(process, place, inline_context + i, &offset, &symbol);
			const bool has_line = SymGetLineFromInlineContext(process, place, inline_context + i, 0, &column, &line);
			print(has_name, has_line, line);
		}
		prepare();
		IMAGEHLP_LINE64 line{.SizeOfStruct = sizeof(IMAGEHLP_LINE64)};
		const bool has_name = SymFromAddr(process, place, &offset, &symbol);
		const bool has_line = has_inline ? SymGetLineFromInlineContext(process, place, inline_context + inline_count, 0, &column, &line) : SymGetLineFromAddr64(process, place, &column, &line);
		print(has_name, has_line, line);
	}
	return EXIT_SUCCESS;
}
