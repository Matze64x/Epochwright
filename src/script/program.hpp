#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "script/functions.hpp"
#include "script/machine.hpp"

namespace script
{
// What a mission has passed to a function.
class Arguments
{
public:
	explicit Arguments(Machine& machine) : machine(machine) {}

	int32_t get_int(uint32_t index) const { return int32_t(machine.get_argument(index)); }
	// only the lowest byte counts
	bool get_bool(uint32_t index) const { return (machine.get_argument(index) & 0xffu) != 0; }
	float get_float(uint32_t index) const { return machine.get_float_argument(index); }
	// empty if there is none
	std::string get_text(uint32_t index) const;
	void set_float(uint32_t index, float value);

private:
	Machine& machine;
};

// The game, as a mission sees it.
class Host
{
public:
	virtual ~Host() = default;

	// Returns what the function returns; numbers without a fraction are exact.
	virtual double call(const FunctionInfo& function, Arguments& arguments) = 0;
	// for actions that wait: whether so much of the cinematic was shown, or all of it
	virtual bool has_cinematic_reached(float seconds) const = 0;
	virtual bool is_cinematic_finished() const = 0;
};

// Runs a mission of Empire Earth II, which is a library with rules: a rule consists of a condition and an action, and is looked at whenever
// one of the variables that it depends on has changed. Actions have several steps, between which they can wait.
class Program
{
public:
	// throws a ScriptError if this isn't a mission
	Program(formats::LibraryImage image, Host& host);
	~Program();

	// before the first tick; everything can throw a ScriptError
	void start();
	// what happens in this time
	void tick(float seconds);
	// the action that comes after the opening of the mission, if it has one
	void run_opening_action();
	uint64_t get_hash() const;

private:
	enum class VariableKind : uint8_t
	{
		// tells when it is changed
		Hot,
		// has always changed
		Dirty,
		// changes again and again after some time
		Periodic,
		// changes once after some time
		Timer
	};
	struct Variable
	{
		uint32_t object;
		VariableKind kind;
		bool is_dirty = false;
		bool is_running = false;
		float seconds_left = 0.0f;
		std::vector<std::size_t> rules{};
	};
	struct Rule
	{
		uint32_t object;
		uint32_t condition;
		uint32_t action;
		bool is_done = false;
	};
	struct Action
	{
		uint32_t object;
		std::vector<uint32_t> steps{};
		std::size_t next_step = 0;
		float seconds_to_wait = 0.0f;
		std::optional<float> cinematic_time{};
		bool waits_for_cinematic = false;
	};

	Host& host;
	Machine machine;
	uint32_t script = 0;
	uint32_t rule_functions = 0;
	uint32_t action_functions = 0;
	uint32_t variable_functions = 0;
	// in the order in which they were made
	std::vector<Variable> variables;
	std::vector<Rule> rules;
	std::deque<Action> actions;
	std::map<uint32_t, std::size_t> variable_indices;
	std::map<uint32_t, std::size_t> rule_indices;

	uint32_t get_export(const std::string& name) const;
	uint32_t add_table(std::span<const uint32_t> entries);
	uint32_t add_host();
	uint32_t add_entity();
	uint32_t add_variable(const std::string& kind);
	Variable& get_variable(uint32_t object);
	Action& get_action(uint32_t object);
	void call_host(const FunctionInfo& function);
	void set_dirty(Variable& variable);
	void set_time(Variable& variable, float seconds);
	void update_variables(float seconds);
	void check_rules();
	void run_actions(float seconds);
	bool is_waiting(Action& action, float seconds) const;
};
} // namespace script
