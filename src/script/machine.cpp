#include "script/machine.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <format>
#include <limits>
#include <map>
#include <string_view>
#include <utility>

namespace script
{
namespace
{
constexpr uint32_t thread_block_size = 4096;
constexpr uint32_t heap_size = 4u << 20u;
constexpr uint32_t stack_size = 1u << 20u;
// Addresses from here on aren't in memory but functions of ours.
constexpr uint32_t first_function = 0xf0000000u;
constexpr uint32_t function_step = 16;
// where the code returns to when it is done
constexpr uint32_t return_address = first_function - function_step;
// of a single call; a mission needs a few thousand
constexpr uint64_t max_instruction_count = 200'000'000;
constexpr uint32_t max_call_depth = 16;
constexpr std::size_t max_text_length = 1u << 16u;

constexpr uint32_t get_mask(uint32_t size)
{
	return size == 1 ? 0xffu : size == 2 ? 0xffffu : 0xffffffffu;
}

constexpr uint32_t get_sign_bit(uint32_t size)
{
	return 1u << (size * 8 - 1);
}

int32_t extend(uint32_t value, uint32_t size)
{
	return size == 1 ? int32_t(int8_t(value)) : size == 2 ? int32_t(int16_t(value)) : int32_t(value);
}
} // namespace

Machine::Machine(formats::LibraryImage new_image) : image(std::move(new_image)), memory(image.bytes)
{
	const uint64_t size = memory.size() + thread_block_size + heap_size + stack_size;
	if (image.base < 4096 || image.base + size >= return_address) throw ScriptError("The library doesn't fit into the memory of its machine");
	// aligned like the pages of the system
	const uint32_t image_size = (uint32_t(memory.size()) + 4095) / 4096 * 4096;
	memory.resize(image_size + thread_block_size + heap_size + stack_size);
	thread_block = image.base + image_size;
	heap_start = heap_end = thread_block + thread_block_size;
	heap_limit = heap_start + heap_size;
	registers[esp] = heap_limit + stack_size - 64;
	// no handlers of exceptions
	write_u32(thread_block, UINT32_MAX);
	add_system_functions();
}

// What the C runtime of the libraries needs to give out memory. There is only one thread.
void Machine::add_system_functions()
{
	const auto returns = [](uint32_t value, uint32_t argument_count) { return [=](Machine& machine) { machine.return_value(value, argument_count); }; };
	const std::map<std::string, Function, std::less<>> known{
		{"HeapAlloc", [](Machine& machine) { machine.return_value(machine.allocate(machine.get_argument(2)), 3); }},
		{"HeapFree", returns(1, 3)},
		{"HeapValidate", returns(1, 3)},
		{"IsBadReadPtr", returns(0, 2)},
		{"IsBadWritePtr", returns(0, 2)},
		{"InitializeCriticalSection", returns(0, 1)},
		{"EnterCriticalSection", returns(0, 1)},
		{"LeaveCriticalSection", returns(0, 1)},
		{"DeleteCriticalSection", returns(0, 1)},
		{"GetLastError", returns(0, 0)},
		{"GetCurrentThreadId", returns(1, 0)},
		{"OutputDebugStringA", returns(0, 1)},
		{"InterlockedIncrement", [](Machine& machine)
		{
			const uint32_t address = machine.get_argument(0);
			const uint32_t value = machine.read_u32(address) + 1;
			machine.write_u32(address, value);
			machine.return_value(value, 1);
		}},
		{"InterlockedDecrement", [](Machine& machine)
		{
			const uint32_t address = machine.get_argument(0);
			const uint32_t value = machine.read_u32(address) - 1;
			machine.write_u32(address, value);
			machine.return_value(value, 1);
		}}
	};
	for (const auto& [address, name] : image.imports)
	{
		const auto function = known.find(name);
		write_u32(address, add_function(function != known.end() ? function->second : [name](Machine&) { throw ScriptError("The library needs " + name + ", which doesn't exist here"); }));
	}
}

uint32_t Machine::add_function(Function function)
{
	functions.push_back(std::move(function));
	return first_function + uint32_t(functions.size() - 1) * function_step;
}

uint32_t Machine::allocate(uint32_t size)
{
	const uint32_t aligned_size = (size + 15u) & ~15u;
	if (size > heap_size || aligned_size > heap_limit - heap_end) throw ScriptError("The library needs too much memory");
	return std::exchange(heap_end, heap_end + aligned_size);
}

std::size_t Machine::find(uint32_t address, uint32_t size) const
{
	const uint32_t position = address - image.base;
	if (address < image.base || position > memory.size() - size) throw ScriptError(std::format("The library uses memory at {:#x}, which it doesn't have", address));
	return position;
}

uint32_t Machine::read_u8(uint32_t address) const
{
	return uint32_t(memory[find(address, 1)]);
}

uint32_t Machine::read_u16(uint32_t address) const
{
	uint16_t value = 0;
	std::memcpy(&value, memory.data() + find(address, 2), 2);
	return value;
}

uint32_t Machine::read_u32(uint32_t address) const
{
	uint32_t value = 0;
	std::memcpy(&value, memory.data() + find(address, 4), 4);
	return value;
}

float Machine::read_float(uint32_t address) const
{
	return std::bit_cast<float>(read_u32(address));
}

double Machine::read_double(uint32_t address) const
{
	return std::bit_cast<double>(uint64_t(read_u32(address)) | uint64_t(read_u32(address + 4)) << 32u);
}

std::string Machine::read_text(uint32_t address) const
{
	std::string text;
	while (const uint32_t character = read_u8(address++))
	{
		text.push_back(char(character));
		if (text.size() > max_text_length) throw ScriptError("The library has a text without an end");
	}
	return text;
}

void Machine::write_u8(uint32_t address, uint32_t value)
{
	memory[find(address, 1)] = std::byte(value);
}

void Machine::write_u16(uint32_t address, uint32_t value)
{
	const uint16_t word = uint16_t(value);
	std::memcpy(memory.data() + find(address, 2), &word, 2);
}

void Machine::write_u32(uint32_t address, uint32_t value)
{
	std::memcpy(memory.data() + find(address, 4), &value, 4);
}

void Machine::write_double(uint32_t address, double value)
{
	const uint64_t bits = std::bit_cast<uint64_t>(value);
	write_u32(address, uint32_t(bits));
	write_u32(address + 4, uint32_t(bits >> 32u));
}

uint32_t Machine::write_text(std::string_view text)
{
	const uint32_t address = allocate(uint32_t(text.size()) + 1);
	for (uint32_t i = 0; i < text.size(); i++) write_u8(address + i, uint8_t(text[i]));
	return address;
}

void Machine::write(uint32_t address, uint32_t size, uint32_t value)
{
	if (size == 1) write_u8(address, value);
	else if (size == 2) write_u16(address, value);
	else write_u32(address, value);
}

uint64_t Machine::get_hash() const
{
	// FNV-1a over what is in use, eight bytes at a time; the stack is empty between calls
	uint64_t hash = 0xcbf29ce484222325u;
	const auto add = [&](uint64_t value) { hash = (hash ^ value) * 0x100000001b3u; hash ^= hash >> 32u; };
	const std::size_t end = heap_end - image.base;
	for (std::size_t i = 0; i + 8 <= end; i += 8)
	{
		uint64_t value = 0;
		std::memcpy(&value, memory.data() + i, 8);
		add(value);
	}
	add(heap_end);
	return hash;
}

uint32_t Machine::call(uint32_t address, std::initializer_list<uint32_t> arguments)
{
	if (call_depth == 0) instruction_count = 0;
	if (call_depth >= max_call_depth) throw ScriptError("The library calls itself too often");
	const std::array<uint32_t, 8> old_registers = registers;
	const uint32_t old_next = next;
	const Flags old_flags = flags;
	for (auto argument = std::rbegin(arguments); argument != std::rend(arguments); ++argument) push(*argument);
	push(return_address);
	next = address;
	call_depth++;
	run();
	call_depth--;
	const uint32_t result = registers[eax];
	registers = old_registers;
	next = old_next;
	flags = old_flags;
	return result;
}

void Machine::run()
{
	while (next != return_address)
	{
		if (next >= first_function) call_function();
		else step();
		if (++instruction_count > max_instruction_count) throw ScriptError("The library doesn't come to an end");
	}
}

void Machine::call_function()
{
	const uint32_t index = (next - first_function) / function_step;
	if (index >= functions.size() || (next - first_function) % function_step != 0) throw ScriptError("The library calls something that doesn't exist");
	const uint32_t address = next;
	const uint32_t old_stack = registers[esp];
	functions[index](*this);
	if (next == address || registers[esp] <= old_stack) throw std::logic_error("A function for scripts didn't return");
}

void Machine::return_value(uint32_t value, uint32_t argument_count)
{
	next = pop();
	registers[esp] += argument_count * 4;
	registers[eax] = value;
}

void Machine::return_float(float value, uint32_t argument_count)
{
	return_value(0, argument_count);
	push_number(double(value));
}

uint32_t Machine::fetch_u8()
{
	return read_u8(next++);
}

uint32_t Machine::fetch_u16()
{
	const uint32_t value = read_u16(next);
	next += 2;
	return value;
}

uint32_t Machine::fetch_u32()
{
	const uint32_t value = read_u32(next);
	next += 4;
	return value;
}

Machine::Operand Machine::fetch_operand(const Prefixes& prefixes)
{
	const uint32_t code = fetch_u8();
	const uint32_t mode = code >> 6u;
	const uint32_t base = code & 7u;
	Operand operand{.reg = uint8_t(base), .digit = uint8_t(code >> 3u & 7u), .is_register = mode == 3};
	if (operand.is_register) return operand;
	if (base == esp)
	{
		const uint32_t scaled = fetch_u8();
		const uint32_t index = scaled >> 3u & 7u;
		const uint32_t scaled_base = scaled & 7u;
		operand.address = scaled_base == ebp && mode == 0 ? fetch_u32() : registers[scaled_base];
		if (index != esp) operand.address += registers[index] << (scaled >> 6u);
	}
	else operand.address = base == ebp && mode == 0 ? fetch_u32() : registers[base];
	if (mode == 1) operand.address += fetch_signed_byte();
	else if (mode == 2) operand.address += fetch_u32();
	if (prefixes.uses_thread_block) operand.address += thread_block;
	return operand;
}

uint32_t Machine::get_register(uint32_t index, uint32_t size) const
{
	if (size == 1) return index < 4 ? registers[index] & 0xffu : registers[index - 4] >> 8u & 0xffu;
	return registers[index] & get_mask(size);
}

void Machine::set_register(uint32_t index, uint32_t size, uint32_t value)
{
	if (size == 4) registers[index] = value;
	else if (size == 2) registers[index] = (registers[index] & 0xffff0000u) | (value & 0xffffu);
	else if (index < 4) registers[index] = (registers[index] & 0xffffff00u) | (value & 0xffu);
	else registers[index - 4] = (registers[index - 4] & 0xffff00ffu) | (value & 0xffu) << 8u;
}

void Machine::set(const Operand& operand, uint32_t size, uint32_t value)
{
	if (operand.is_register) set_register(operand.reg, size, value);
	else write(operand.address, size, value);
}

void Machine::push(uint32_t value)
{
	if (registers[esp] < heap_limit + 4) throw ScriptError("The library needs too much of its stack");
	registers[esp] -= 4;
	write_u32(registers[esp], value);
}

uint32_t Machine::pop()
{
	const uint32_t value = read_u32(registers[esp]);
	registers[esp] += 4;
	return value;
}

void Machine::set_result_flags(uint32_t value, uint32_t size)
{
	flags.zero = (value & get_mask(size)) == 0;
	flags.sign = (value & get_sign_bit(size)) != 0;
	flags.parity = std::popcount(value & 0xffu) % 2 == 0;
}

// the eight of them in the order of their codes; comparing is subtracting without keeping the result
uint32_t Machine::calculate(uint32_t operation, uint32_t a, uint32_t b, uint32_t size)
{
	const uint32_t mask = get_mask(size);
	const uint32_t sign = get_sign_bit(size);
	a &= mask;
	b &= mask;
	uint32_t result = 0;
	switch (operation)
	{
	case 0:
	case 2:
	{
		const uint64_t sum = uint64_t(a) + b + (operation == 2 && flags.carry ? 1u : 0u);
		result = uint32_t(sum) & mask;
		flags.carry = sum > mask;
		flags.overflow = ((a ^ result) & (b ^ result) & sign) != 0;
		break;
	}
	case 3:
	case 5:
	case 7:
	{
		const uint64_t subtrahend = uint64_t(b) + (operation == 3 && flags.carry ? 1u : 0u);
		result = uint32_t(a - subtrahend) & mask;
		flags.carry = a < subtrahend;
		flags.overflow = ((a ^ b) & (a ^ result) & sign) != 0;
		break;
	}
	default:
		result = operation == 1 ? a | b : operation == 4 ? a & b : a ^ b;
		flags.carry = false;
		flags.overflow = false;
		break;
	}
	set_result_flags(result, size);
	return result;
}

uint32_t Machine::shift(uint32_t operation, uint32_t value, uint32_t count, uint32_t size)
{
	count &= 31u;
	const uint32_t bits = size * 8;
	const uint32_t mask = get_mask(size);
	value &= mask;
	if (count == 0) return value;
	switch (operation)
	{
	case 0:
		count %= bits;
		value = count == 0 ? value : (value << count | value >> (bits - count)) & mask;
		flags.carry = (value & 1u) != 0;
		return value;
	case 1:
		count %= bits;
		value = count == 0 ? value : (value >> count | value << (bits - count)) & mask;
		flags.carry = (value & get_sign_bit(size)) != 0;
		return value;
	case 4:
	case 6:
	{
		const uint64_t shifted = uint64_t(value) << count;
		flags.carry = (shifted >> bits & 1u) != 0;
		value = uint32_t(shifted) & mask;
		flags.overflow = ((value & get_sign_bit(size)) != 0) != flags.carry;
		break;
	}
	case 5:
		flags.overflow = (value & get_sign_bit(size)) != 0;
		flags.carry = (value >> (count - 1) & 1u) != 0;
		value >>= count;
		break;
	case 7:
	{
		const int64_t number = extend(value, size);
		flags.overflow = false;
		flags.carry = (number >> (count - 1) & 1) != 0;
		value = uint32_t(number >> count) & mask;
		break;
	}
	default:
		throw ScriptError("The library uses an unknown shift");
	}
	set_result_flags(value, size);
	return value;
}

bool Machine::is_met(uint32_t condition) const
{
	bool result = false;
	switch (condition >> 1u)
	{
	case 0:
		result = flags.overflow;
		break;
	case 1:
		result = flags.carry;
		break;
	case 2:
		result = flags.zero;
		break;
	case 3:
		result = flags.carry || flags.zero;
		break;
	case 4:
		result = flags.sign;
		break;
	case 5:
		result = flags.parity;
		break;
	case 6:
		result = flags.sign != flags.overflow;
		break;
	default:
		result = flags.zero || flags.sign != flags.overflow;
		break;
	}
	return result != ((condition & 1u) != 0);
}

void Machine::fail_unknown(uint32_t opcode) const
{
	throw ScriptError(std::format("The library uses the unknown instruction {:#x} before {:#x}", opcode, next));
}

void Machine::step()
{
	Prefixes prefixes;
	uint32_t opcode = fetch_u8();
	while (true)
	{
		if (opcode == 0x66) prefixes.is_word = true;
		else if (opcode == 0x64) prefixes.uses_thread_block = true;
		else if (opcode == 0xf3) prefixes.repeats = true;
		else if (opcode == 0xf2) prefixes.repeats_unequal = true;
		else break;
		opcode = fetch_u8();
	}
	const uint32_t full_size = prefixes.is_word ? 2 : 4;
	// most instructions come for bytes and for more
	const uint32_t size = (opcode & 1u) != 0 ? full_size : 1;
	if (opcode < 0x40 && (opcode & 7u) < 6)
	{
		const uint32_t operation = opcode >> 3u;
		const uint32_t form = opcode & 7u;
		if (form >= 4)
		{
			const uint32_t result = calculate(operation, get_register(eax, size), fetch(size), size);
			if (operation != 7) set_register(eax, size, result);
			return;
		}
		const Operand operand = fetch_operand(prefixes);
		const bool writes_register = form >= 2;
		const uint32_t first = writes_register ? get_register(operand.digit, size) : get(operand, size);
		const uint32_t second = writes_register ? get(operand, size) : get_register(operand.digit, size);
		const uint32_t result = calculate(operation, first, second, size);
		if (operation == 7) return;
		if (writes_register) set_register(operand.digit, size, result);
		else set(operand, size, result);
		return;
	}
	const uint32_t index = opcode & 7u;
	switch (opcode & 0xf8u)
	{
	case 0x40:
	case 0x48:
	{
		// the carry stays
		const bool carry = flags.carry;
		set_register(index, full_size, calculate(opcode < 0x48 ? 0 : 5, get_register(index, full_size), 1, full_size));
		flags.carry = carry;
		return;
	}
	case 0x50:
		push(registers[index]);
		return;
	case 0x58:
		registers[index] = pop();
		return;
	case 0x70:
	case 0x78:
	{
		const uint32_t distance = fetch_signed_byte();
		if (is_met(opcode & 15u)) next += distance;
		return;
	}
	case 0xb0:
		set_register(index, 1, fetch_u8());
		return;
	case 0xb8:
		set_register(index, full_size, fetch(full_size));
		return;
	case 0xd8:
		step_number(opcode, prefixes);
		return;
	default:
		break;
	}
	switch (opcode)
	{
	case 0x0f:
		step_extended(prefixes);
		break;
	case 0x68:
		push(fetch_u32());
		break;
	case 0x6a:
		push(fetch_signed_byte());
		break;
	case 0x69:
	case 0x6b:
	{
		const Operand operand = fetch_operand(prefixes);
		const int64_t factor = opcode == 0x6b ? int32_t(fetch_signed_byte()) : extend(fetch(full_size), full_size);
		const int64_t product = factor * extend(get(operand, full_size), full_size);
		set_register(operand.digit, full_size, uint32_t(product));
		flags.carry = flags.overflow = product != extend(uint32_t(product), full_size);
		break;
	}
	case 0x80:
	case 0x81:
	case 0x83:
	{
		const Operand operand = fetch_operand(prefixes);
		const uint32_t value = opcode == 0x83 ? fetch_signed_byte() : fetch(size);
		const uint32_t result = calculate(operand.digit, get(operand, size), value, size);
		if (operand.digit != 7) set(operand, size, result);
		break;
	}
	case 0x84:
	case 0x85:
	{
		const Operand operand = fetch_operand(prefixes);
		calculate(4, get(operand, size), get_register(operand.digit, size), size);
		break;
	}
	case 0x86:
	case 0x87:
	{
		const Operand operand = fetch_operand(prefixes);
		const uint32_t value = get(operand, size);
		set(operand, size, get_register(operand.digit, size));
		set_register(operand.digit, size, value);
		break;
	}
	case 0x88:
	case 0x89:
	{
		const Operand operand = fetch_operand(prefixes);
		set(operand, size, get_register(operand.digit, size));
		break;
	}
	case 0x8a:
	case 0x8b:
	{
		const Operand operand = fetch_operand(prefixes);
		set_register(operand.digit, size, get(operand, size));
		break;
	}
	case 0x8d:
	{
		const Operand operand = fetch_operand(prefixes);
		if (operand.is_register) fail_unknown(opcode);
		set_register(operand.digit, full_size, operand.address);
		break;
	}
	case 0x8f:
	{
		const uint32_t value = pop();
		set(fetch_operand(prefixes), 4, value);
		break;
	}
	case 0x90:
	// waiting for the numbers to be done
	case 0x9b:
		break;
	case 0x98:
		if (prefixes.is_word) set_register(eax, 2, uint32_t(extend(registers[eax], 1)));
		else registers[eax] = uint32_t(extend(registers[eax], 2));
		break;
	case 0x99:
		set_register(edx, full_size, (get_register(eax, full_size) & get_sign_bit(full_size)) != 0 ? UINT32_MAX : 0);
		break;
	case 0x9e:
	{
		const uint32_t value = get_register(4, 1);
		flags.carry = (value & 1u) != 0;
		flags.parity = (value & 4u) != 0;
		flags.zero = (value & 0x40u) != 0;
		flags.sign = (value & 0x80u) != 0;
		break;
	}
	case 0xa0:
	case 0xa1:
		set_register(eax, size, read(fetch_u32() + (prefixes.uses_thread_block ? thread_block : 0), size));
		break;
	case 0xa2:
	case 0xa3:
		write(fetch_u32() + (prefixes.uses_thread_block ? thread_block : 0), size, get_register(eax, size));
		break;
	case 0xa8:
	case 0xa9:
		calculate(4, get_register(eax, size), fetch(size), size);
		break;
	case 0xa4:
	case 0xa5:
	case 0xa6:
	case 0xa7:
	case 0xaa:
	case 0xab:
	case 0xac:
	case 0xad:
	case 0xae:
	case 0xaf:
		step_text(opcode, prefixes);
		break;
	case 0xc0:
	case 0xc1:
	case 0xd0:
	case 0xd1:
	case 0xd2:
	case 0xd3:
	{
		const Operand operand = fetch_operand(prefixes);
		const uint32_t count = opcode < 0xd0 ? fetch_u8() : opcode < 0xd2 ? 1 : registers[ecx];
		set(operand, size, shift(operand.digit, get(operand, size), count, size));
		break;
	}
	case 0xc2:
	{
		const uint32_t byte_count = fetch_u16();
		next = pop();
		registers[esp] += byte_count;
		break;
	}
	case 0xc3:
		next = pop();
		break;
	case 0xc6:
	case 0xc7:
	{
		const Operand operand = fetch_operand(prefixes);
		set(operand, size, fetch(size));
		break;
	}
	case 0xc9:
		registers[esp] = registers[ebp];
		registers[ebp] = pop();
		break;
	case 0xe8:
	{
		const uint32_t distance = fetch_u32();
		push(next);
		next += distance;
		break;
	}
	case 0xe9:
	{
		const uint32_t distance = fetch_u32();
		next += distance;
		break;
	}
	case 0xeb:
	{
		const uint32_t distance = fetch_signed_byte();
		next += distance;
		break;
	}
	case 0xf6:
	case 0xf7:
		step_unary(size, prefixes);
		break;
	case 0xf8:
	case 0xf9:
		flags.carry = opcode == 0xf9;
		break;
	case 0xfc:
	case 0xfd:
		flags.direction = opcode == 0xfd;
		break;
	case 0xfe:
	case 0xff:
		step_indirect(size, prefixes);
		break;
	default:
		fail_unknown(opcode);
	}
}

// those with two bytes
void Machine::step_extended(const Prefixes& prefixes)
{
	const uint32_t opcode = fetch_u8();
	const uint32_t full_size = prefixes.is_word ? 2 : 4;
	switch (opcode >> 4u)
	{
	case 0x8:
	{
		const uint32_t distance = fetch_u32();
		if (is_met(opcode & 15u)) next += distance;
		return;
	}
	case 0x9:
		set(fetch_operand(prefixes), 1, is_met(opcode & 15u) ? 1 : 0);
		return;
	default:
		break;
	}
	switch (opcode)
	{
	case 0xaf:
	{
		const Operand operand = fetch_operand(prefixes);
		const int64_t product = int64_t(extend(get_register(operand.digit, full_size), full_size)) * extend(get(operand, full_size), full_size);
		set_register(operand.digit, full_size, uint32_t(product));
		flags.carry = flags.overflow = product != extend(uint32_t(product), full_size);
		break;
	}
	case 0xb6:
	case 0xb7:
	{
		const Operand operand = fetch_operand(prefixes);
		set_register(operand.digit, full_size, get(operand, opcode == 0xb6 ? 1 : 2));
		break;
	}
	case 0xbe:
	case 0xbf:
	{
		const Operand operand = fetch_operand(prefixes);
		const uint32_t size = opcode == 0xbe ? 1 : 2;
		set_register(operand.digit, full_size, uint32_t(extend(get(operand, size), size)));
		break;
	}
	default:
		fail_unknown(0x0f00u | opcode);
	}
}

void Machine::step_unary(uint32_t size, const Prefixes& prefixes)
{
	const Operand operand = fetch_operand(prefixes);
	const uint32_t value = get(operand, size);
	if (operand.digit >= 4 && size != 4) fail_unknown(0xf6);
	switch (operand.digit)
	{
	case 0:
	case 1:
		calculate(4, value, fetch(size), size);
		break;
	case 2:
		set(operand, size, ~value);
		break;
	case 3:
		set(operand, size, calculate(5, 0, value, size));
		break;
	case 4:
	{
		const uint64_t product = uint64_t(registers[eax]) * value;
		registers[eax] = uint32_t(product);
		registers[edx] = uint32_t(product >> 32u);
		flags.carry = flags.overflow = registers[edx] != 0;
		break;
	}
	case 5:
	{
		const int64_t product = int64_t(int32_t(registers[eax])) * int32_t(value);
		registers[eax] = uint32_t(product);
		registers[edx] = uint32_t(uint64_t(product) >> 32u);
		flags.carry = flags.overflow = product != int32_t(registers[eax]);
		break;
	}
	case 6:
	{
		const uint64_t dividend = uint64_t(registers[edx]) << 32u | registers[eax];
		if (value == 0 || dividend / value > UINT32_MAX) throw ScriptError("The library divides by zero");
		registers[eax] = uint32_t(dividend / value);
		registers[edx] = uint32_t(dividend % value);
		break;
	}
	default:
	{
		const int64_t dividend = int64_t(uint64_t(registers[edx]) << 32u | registers[eax]);
		const int64_t divisor = int32_t(value);
		if (divisor == 0 || (divisor == -1 && dividend == std::numeric_limits<int64_t>::min())) throw ScriptError("The library divides by zero");
		const int64_t quotient = dividend / divisor;
		if (quotient != int32_t(quotient)) throw ScriptError("The library divides by a number that is too small");
		registers[eax] = uint32_t(int32_t(quotient));
		registers[edx] = uint32_t(int32_t(dividend % divisor));
		break;
	}
	}
}

void Machine::step_indirect(uint32_t size, const Prefixes& prefixes)
{
	const Operand operand = fetch_operand(prefixes);
	const uint32_t value = get(operand, size);
	if (operand.digit <= 1)
	{
		const bool carry = flags.carry;
		set(operand, size, calculate(operand.digit == 0 ? 0 : 5, value, 1, size));
		flags.carry = carry;
		return;
	}
	if (size != 4) fail_unknown(0xff);
	switch (operand.digit)
	{
	case 2:
		push(next);
		next = value;
		break;
	case 4:
		next = value;
		break;
	case 6:
		push(value);
		break;
	default:
		fail_unknown(0xff);
	}
}

// copies, compares or fills many bytes at once
void Machine::step_text(uint32_t opcode, const Prefixes& prefixes)
{
	const uint32_t size = (opcode & 1u) == 0 ? 1 : prefixes.is_word ? 2 : 4;
	const uint32_t step = flags.direction ? 0u - size : size;
	const uint32_t kind = opcode & 0xfeu;
	const bool is_repeated = prefixes.repeats || prefixes.repeats_unequal;
	const bool compares = kind == 0xa6 || kind == 0xae;
	while (!is_repeated || registers[ecx] != 0)
	{
		if (kind == 0xa4) write(registers[edi], size, read(registers[esi], size));
		else if (kind == 0xa6) calculate(7, read(registers[esi], size), read(registers[edi], size), size);
		else if (kind == 0xaa) write(registers[edi], size, get_register(eax, size));
		else if (kind == 0xac) set_register(eax, size, read(registers[esi], size));
		else calculate(7, get_register(eax, size), read(registers[edi], size), size);
		if (kind == 0xa4 || kind == 0xa6 || kind == 0xac) registers[esi] += step;
		if (kind != 0xac) registers[edi] += step;
		if (!is_repeated) break;
		registers[ecx]--;
		instruction_count++;
		if (compares && flags.zero != prefixes.repeats) break;
	}
}

void Machine::push_number(double value)
{
	number_top = (number_top + 7) % 8;
	numbers[number_top] = value;
}

double Machine::pop_number()
{
	const double value = numbers[number_top];
	number_top = (number_top + 1) % 8;
	return value;
}

int64_t Machine::round_number(double value) const
{
	double rounded = 0.0;
	switch (number_control >> 10u & 3u)
	{
	case 0:
	{
		// to the nearest one, and to the even one of two, whatever the program's own rounding is
		rounded = std::floor(value);
		const double rest = value - rounded;
		if (rest > 0.5 || (rest == 0.5 && std::fmod(rounded, 2.0) != 0.0)) rounded += 1.0;
		break;
	}
	case 1:
		rounded = std::floor(value);
		break;
	case 2:
		rounded = std::ceil(value);
		break;
	default:
		rounded = std::trunc(value);
		break;
	}
	constexpr double limit = 9223372036854775808.0;
	// what a processor stores for those that don't fit
	if (!(rounded >= -limit && rounded < limit)) return std::numeric_limits<int64_t>::min();
	return int64_t(rounded);
}

void Machine::compare_numbers(double a, double b)
{
	const bool is_unordered = std::isnan(a) || std::isnan(b);
	number_status = (is_unordered || a < b ? 0x100u : 0u) | (is_unordered ? 0x400u : 0u) | (is_unordered || a == b ? 0x4000u : 0u);
}

double Machine::calculate_number(uint32_t operation, double a, double b)
{
	switch (operation)
	{
	case 0:
		return a + b;
	case 1:
		return a * b;
	case 4:
		return a - b;
	case 5:
		return b - a;
	case 6:
		return a / b;
	default:
		return b / a;
	}
}

void Machine::step_number(uint32_t opcode, const Prefixes& prefixes)
{
	const Operand operand = fetch_operand(prefixes);
	const uint32_t operation = operand.digit;
	if (operand.is_register)
	{
		step_number_register(opcode, operation, operand.reg);
		return;
	}
	const uint32_t address = operand.address;
	// calculations with a float, an int, a double or a short
	if ((opcode & 1u) == 0)
	{
		const double value = opcode == 0xd8 ? double(read_float(address)) : opcode == 0xda ? double(int32_t(read_u32(address))) : opcode == 0xdc ? read_double(address) : double(extend(read_u16(address), 2));
		double& top = get_number(0);
		if (operation == 2 || operation == 3)
		{
			compare_numbers(top, value);
			if (operation == 3) pop_number();
		}
		else top = calculate_number(operation, top, value);
		return;
	}
	const uint32_t code = opcode << 4u | operation;
	switch (code)
	{
	case 0xd90:
		push_number(double(read_float(address)));
		break;
	case 0xd92:
	case 0xd93:
		write_u32(address, std::bit_cast<uint32_t>(float(get_number(0))));
		if (operation == 3) pop_number();
		break;
	case 0xd95:
		number_control = read_u16(address);
		break;
	case 0xd97:
		write_u16(address, number_control);
		break;
	case 0xdb0:
		push_number(double(int32_t(read_u32(address))));
		break;
	case 0xdb2:
	case 0xdb3:
	{
		const int64_t value = round_number(get_number(0));
		write_u32(address, value == int32_t(value) ? uint32_t(int32_t(value)) : 0x80000000u);
		if (operation == 3) pop_number();
		break;
	}
	case 0xdd0:
		push_number(read_double(address));
		break;
	case 0xdd2:
	case 0xdd3:
		write_double(address, get_number(0));
		if (operation == 3) pop_number();
		break;
	case 0xdf0:
		push_number(double(extend(read_u16(address), 2)));
		break;
	case 0xdf5:
		push_number(double(int64_t(uint64_t(read_u32(address)) | uint64_t(read_u32(address + 4)) << 32u)));
		break;
	case 0xdf7:
	{
		const uint64_t value = uint64_t(round_number(pop_number()));
		write_u32(address, uint32_t(value));
		write_u32(address + 4, uint32_t(value >> 32u));
		break;
	}
	default:
		fail_unknown(opcode);
	}
}

void Machine::step_number_register(uint32_t opcode, uint32_t operation, uint32_t index)
{
	const auto swap = [&] { std::swap(get_number(0), get_number(index)); };
	switch (opcode)
	{
	case 0xd8:
		if (operation == 2 || operation == 3)
		{
			compare_numbers(get_number(0), get_number(index));
			if (operation == 3) pop_number();
		}
		else get_number(0) = calculate_number(operation, get_number(0), get_number(index));
		return;
	case 0xdc:
	case 0xde:
		if (opcode == 0xde && operation == 3 && index == 1)
		{
			compare_numbers(get_number(0), get_number(1));
			pop_number();
			pop_number();
			return;
		}
		if (operation == 2 || operation == 3) break;
		// the roles of both are swapped here
		get_number(index) = calculate_number(operation < 4 ? operation : operation ^ 1u, get_number(index), get_number(0));
		if (opcode == 0xde) pop_number();
		return;
	case 0xdd:
		if (operation == 0) return;
		if (operation == 2 || operation == 3)
		{
			get_number(index) = get_number(0);
			if (operation == 3) pop_number();
			return;
		}
		if (operation == 4 || operation == 5)
		{
			compare_numbers(get_number(0), get_number(index));
			if (operation == 5) pop_number();
			return;
		}
		break;
	case 0xda:
		if (operation == 5 && index == 1)
		{
			compare_numbers(get_number(0), get_number(1));
			pop_number();
			pop_number();
			return;
		}
		break;
	case 0xdf:
		if (operation == 4 && index == 0)
		{
			set_register(eax, 2, number_status | number_top << 11u);
			return;
		}
		break;
	case 0xd9:
	{
		if (operation == 0)
		{
			push_number(get_number(index));
			return;
		}
		if (operation == 1)
		{
			swap();
			return;
		}
		double& top = get_number(0);
		switch (operation << 4u | index)
		{
		case 0x40:
			top = -top;
			return;
		case 0x41:
			top = std::abs(top);
			return;
		case 0x44:
			compare_numbers(top, 0.0);
			return;
		case 0x50:
			push_number(1.0);
			return;
		case 0x56:
			push_number(0.0);
			return;
		case 0x72:
			top = std::sqrt(top);
			return;
		case 0x74:
			top = double(round_number(top));
			return;
		default:
			break;
		}
		break;
	}
	default:
		break;
	}
	fail_unknown(opcode << 8u | operation << 3u | index);
}
} // namespace script
