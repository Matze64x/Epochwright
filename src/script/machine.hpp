#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

#include "formats/library_image.hpp"

namespace script
{
// The code did something that it can't do here. It can't harm anything: it only sees the memory of its machine.
class ScriptError : public std::runtime_error
{
public:
	using std::runtime_error::runtime_error;
};

// Runs 32-bit x86 code without a processor for it: what the compiler of the missions' libraries uses, and nothing of the system but some
// memory. It does the same on every machine: numbers with a fraction are rounded to 53 bits, as the libraries expect.
class Machine
{
public:
	// what the code can call; it takes its arguments itself, see Call
	using Function = std::function<void(Machine&)>;

	explicit Machine(formats::LibraryImage image);
	// functions refer to it
	Machine(const Machine&) = delete;
	Machine& operator=(const Machine&) = delete;

	const formats::LibraryImage& get_image() const { return image; }

	// The address by which the code can call it.
	uint32_t add_function(Function function);
	// for the code, filled with zeros; never freed, except by the code itself
	uint32_t allocate(uint32_t size);

	uint32_t read_u8(uint32_t address) const;
	uint32_t read_u16(uint32_t address) const;
	uint32_t read_u32(uint32_t address) const;
	float read_float(uint32_t address) const;
	// up to the terminating zero
	std::string read_text(uint32_t address) const;
	void write_u8(uint32_t address, uint32_t value);
	void write_u16(uint32_t address, uint32_t value);
	void write_u32(uint32_t address, uint32_t value);
	uint32_t write_text(std::string_view text);

	// Calls a function of the code whose arguments the caller removes, and returns what it returns. A function that the code calls can use it as well.
	uint32_t call(uint32_t address, std::initializer_list<uint32_t> arguments);

	// Within a function that the code has called. Arguments of 4 bytes are counted from 0, without the object.
	uint32_t get_argument(uint32_t index) const { return read_u32(registers[esp] + 4 + index * 4); }
	float get_float_argument(uint32_t index) const { return read_float(registers[esp] + 4 + index * 4); }
	// the object whose function it is
	uint32_t get_object() const { return registers[ecx]; }
	// has to be the last thing that the function does; removes that many arguments
	void return_value(uint32_t value, uint32_t argument_count);
	void return_float(float value, uint32_t argument_count);

	// what the state of a game includes: everything that the code can have changed
	uint64_t get_hash() const;

private:
	enum Register : uint8_t
	{
		eax,
		ecx,
		edx,
		ebx,
		esp,
		ebp,
		esi,
		edi
	};
	struct Flags
	{
		bool carry = false;
		bool parity = false;
		bool zero = false;
		bool sign = false;
		bool overflow = false;
		bool direction = false;
	};
	// of an instruction, which is a register or has an address
	struct Operand
	{
		uint8_t reg = 0;
		uint8_t digit = 0;
		bool is_register = false;
		uint32_t address = 0;
	};
	struct Prefixes
	{
		bool is_word = false;
		bool repeats = false;
		bool repeats_unequal = false;
		bool uses_thread_block = false;
	};

	formats::LibraryImage image;
	// the image, then the block of the thread, the heap and the stack
	std::vector<std::byte> memory;
	uint32_t thread_block = 0;
	uint32_t heap_start = 0;
	uint32_t heap_end = 0;
	uint32_t heap_limit = 0;
	std::array<uint32_t, 8> registers{};
	uint32_t next = 0;
	Flags flags;
	std::array<double, 8> numbers{};
	uint32_t number_top = 0;
	uint32_t number_control = 0x027f;
	uint32_t number_status = 0;
	std::vector<Function> functions;
	uint64_t instruction_count = 0;
	uint32_t call_depth = 0;

	std::size_t find(uint32_t address, uint32_t size) const;
	void add_system_functions();
	void run();
	void step();
	void call_function();

	uint32_t fetch_u8();
	uint32_t fetch_u16();
	uint32_t fetch_u32();
	uint32_t fetch(uint32_t size) { return size == 1 ? fetch_u8() : size == 2 ? fetch_u16() : fetch_u32(); }
	uint32_t fetch_signed_byte() { return uint32_t(int32_t(int8_t(fetch_u8()))); }
	Operand fetch_operand(const Prefixes& prefixes);
	uint32_t read(uint32_t address, uint32_t size) const { return size == 1 ? read_u8(address) : size == 2 ? read_u16(address) : read_u32(address); }
	void write(uint32_t address, uint32_t size, uint32_t value);
	uint32_t get_register(uint32_t index, uint32_t size) const;
	void set_register(uint32_t index, uint32_t size, uint32_t value);
	uint32_t get(const Operand& operand, uint32_t size) const { return operand.is_register ? get_register(operand.reg, size) : read(operand.address, size); }
	void set(const Operand& operand, uint32_t size, uint32_t value);
	void push(uint32_t value);
	uint32_t pop();

	void set_result_flags(uint32_t value, uint32_t size);
	uint32_t calculate(uint32_t operation, uint32_t a, uint32_t b, uint32_t size);
	uint32_t shift(uint32_t operation, uint32_t value, uint32_t count, uint32_t size);
	bool is_met(uint32_t condition) const;
	void step_extended(const Prefixes& prefixes);
	void step_unary(uint32_t size, const Prefixes& prefixes);
	void step_indirect(uint32_t size, const Prefixes& prefixes);
	void step_text(uint32_t opcode, const Prefixes& prefixes);

	double& get_number(uint32_t index) { return numbers[(number_top + index) % 8]; }
	void push_number(double value);
	double pop_number();
	double read_double(uint32_t address) const;
	void write_double(uint32_t address, double value);
	int64_t round_number(double value) const;
	void compare_numbers(double a, double b);
	static double calculate_number(uint32_t operation, double a, double b);
	void step_number(uint32_t opcode, const Prefixes& prefixes);
	void step_number_register(uint32_t opcode, uint32_t operation, uint32_t index);
	[[noreturn]] void fail_unknown(uint32_t opcode) const;
};
} // namespace script
