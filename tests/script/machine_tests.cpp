#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <string>
#include <utility>

#include <catch2/catch_test_macros.hpp>

#include "script/machine.hpp"

using script::Machine;
using script::ScriptError;

namespace
{
constexpr uint32_t base = 0x10000000;

formats::LibraryImage make_image(std::initializer_list<int> code)
{
	formats::LibraryImage image{.base = base, .bytes = {}, .exports = {}, .imports = {}};
	for (const int byte : code) image.bytes.push_back(std::byte(byte));
	return image;
}
} // namespace

TEST_CASE("the machine calculates with arguments")
{
	// mov eax, [esp+4]; imul eax, [esp+8]; sub eax, 5; ret
	Machine machine(make_image({0x8b, 0x44, 0x24, 0x04, 0x0f, 0xaf, 0x44, 0x24, 0x08, 0x83, 0xe8, 0x05, 0xc3}));
	CHECK(machine.call(base, {6, 7}) == 37);
	CHECK(machine.call(base, {uint32_t(-3), 4}) == uint32_t(-17));
}

TEST_CASE("the machine compares numbers with and without a sign")
{
	// mov eax, [esp+4]; cmp eax, [esp+8]; setl al; setb ah; movzx eax, ax; ret
	Machine machine(make_image({0x8b, 0x44, 0x24, 0x04, 0x3b, 0x44, 0x24, 0x08, 0x0f, 0x9c, 0xc0, 0x0f, 0x92, 0xc4, 0x0f, 0xb7, 0xc0, 0xc3}));
	CHECK(machine.call(base, {1, 2}) == 0x101);
	CHECK(machine.call(base, {2, 1}) == 0);
	CHECK(machine.call(base, {uint32_t(-1), 1}) == 0x001);
	CHECK(machine.call(base, {1, uint32_t(-1)}) == 0x100);
	CHECK(machine.call(base, {0x80000000u, 0x7fffffffu}) == 0x001);
}

TEST_CASE("the machine loops")
{
	// xor eax, eax; mov ecx, [esp+4]; add eax, ecx; dec ecx; jne to the addition; ret
	Machine machine(make_image({0x33, 0xc0, 0x8b, 0x4c, 0x24, 0x04, 0x03, 0xc1, 0x49, 0x75, 0xfb, 0xc3}));
	CHECK(machine.call(base, {100}) == 5050);
}

TEST_CASE("the machine calculates with fractions")
{
	// fld [esp+4]; fmul [esp+8]; fcomp [esp+4]; fnstsw ax; test ah, 1; setne al; movzx eax, al; ret
	Machine machine(make_image({0xd9, 0x44, 0x24, 0x04, 0xd8, 0x4c, 0x24, 0x08, 0xd8, 0x5c, 0x24, 0x04, 0xdf, 0xe0, 0xf6, 0xc4, 0x01, 0x0f, 0x95, 0xc0, 0x0f, 0xb6, 0xc0, 0xc3}));
	const uint32_t two = 0x40000000;
	const uint32_t half = 0x3f000000;
	CHECK(machine.call(base, {two, half}) == 1);
	CHECK(machine.call(base, {two, two}) == 0);
}

TEST_CASE("the machine fills and copies memory")
{
	// push edi; mov edi, [esp+8]; mov ecx, 4; mov eax, [esp+12]; rep stosd; pop edi; ret
	Machine machine(make_image({0x57, 0x8b, 0x7c, 0x24, 0x08, 0xb9, 0x04, 0x00, 0x00, 0x00, 0x8b, 0x44, 0x24, 0x0c, 0xf3, 0xab, 0x5f, 0xc3}));
	const uint32_t buffer = machine.allocate(20);
	machine.call(base, {buffer, 0x01020304});
	CHECK(machine.read_u32(buffer) == 0x01020304);
	CHECK(machine.read_u32(buffer + 12) == 0x01020304);
	CHECK(machine.read_u32(buffer + 16) == 0);
}

TEST_CASE("the code can call functions of ours")
{
	// mov ecx, [esp+4]; push 7; push 3; mov edx, [ecx]; call [edx+4]; add eax, 1; ret
	Machine machine(make_image({0x8b, 0x4c, 0x24, 0x04, 0x6a, 0x07, 0x6a, 0x03, 0x8b, 0x11, 0xff, 0x52, 0x04, 0x83, 0xc0, 0x01, 0xc3}));
	const uint32_t object = machine.allocate(4);
	const uint32_t table = machine.allocate(8);
	machine.write_u32(object, table);
	uint32_t seen_object = 0;
	machine.write_u32(table + 4, machine.add_function([&](Machine& caller)
	{
		seen_object = caller.get_object();
		caller.return_value(caller.get_argument(0) * 10 + caller.get_argument(1), 2);
	}));
	CHECK(machine.call(base, {object}) == 38);
	CHECK(seen_object == object);
}

TEST_CASE("the machine keeps the code in its memory")
{
	SECTION("reading somewhere else")
	{
		// mov eax, [0]; ret
		Machine machine(make_image({0xa1, 0x00, 0x00, 0x00, 0x00, 0xc3}));
		CHECK_THROWS_AS(machine.call(base, {}), ScriptError);
	}
	SECTION("writing somewhere else")
	{
		// mov eax, [esp+4]; mov [eax], eax; ret
		Machine machine(make_image({0x8b, 0x44, 0x24, 0x04, 0x89, 0x00, 0xc3}));
		CHECK_THROWS_AS(machine.call(base, {0xffffffff}), ScriptError);
		CHECK_THROWS_AS(machine.call(base, {base - 1}), ScriptError);
	}
	SECTION("a call of itself without an end")
	{
		Machine machine(make_image({0xe8, 0xfb, 0xff, 0xff, 0xff}));
		CHECK_THROWS_AS(machine.call(base, {}), ScriptError);
	}
	SECTION("dividing by zero")
	{
		// xor ecx, ecx; div ecx
		Machine machine(make_image({0x33, 0xc9, 0xf7, 0xf1}));
		CHECK_THROWS_AS(machine.call(base, {}), ScriptError);
	}
	SECTION("talking to devices")
	{
		// in al, dx
		Machine machine(make_image({0xec}));
		CHECK_THROWS_AS(machine.call(base, {}), ScriptError);
	}
	SECTION("the system")
	{
		formats::LibraryImage image = make_image({0xff, 0x15, 0x08, 0x00, 0x00, 0x10, 0xc3, 0x00, 0x00, 0x00, 0x00, 0x00});
		image.imports[base + 8] = "DeleteFileA";
		Machine machine(std::move(image));
		CHECK_THROWS_AS(machine.call(base, {}), ScriptError);
	}
}

TEST_CASE("the hash of a machine tells whether its memory is the same")
{
	// mov eax, [esp+4]; mov [eax], 1; ret
	const auto make = [] { return make_image({0x8b, 0x44, 0x24, 0x04, 0xc7, 0x00, 0x01, 0x00, 0x00, 0x00, 0xc3}); };
	Machine a(make());
	Machine b(make());
	const uint32_t address = a.allocate(16);
	b.allocate(16);
	CHECK(a.get_hash() == b.get_hash());
	a.call(base, {address});
	CHECK(a.get_hash() != b.get_hash());
	b.call(base, {address});
	CHECK(a.get_hash() == b.get_hash());
}
