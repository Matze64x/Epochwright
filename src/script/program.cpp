#include "script/program.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <utility>

namespace script
{
namespace
{
constexpr uint32_t library_version = 0x7a;
// Where the code of the libraries itself looks into variables.
constexpr uint32_t variable_size = 0x60;
constexpr uint32_t value_offset = 0x18;
constexpr uint32_t period_offset = 0x30;
// where the entity has what makes rules
constexpr uint32_t rule_maker_offset = 0x18;
constexpr uint32_t object_size = 0x20;
// a step can start the same action again, so there has to be an end
constexpr std::size_t max_action_count = 4096;
constexpr std::size_t max_step_count = 1024;
constexpr std::size_t max_variable_count = 4096;

float read_seconds(const Machine& machine)
{
	const float seconds = machine.get_float_argument(0);
	return seconds >= 0.0f ? seconds : 0.0f;
}
} // namespace

std::string Arguments::get_text(uint32_t index) const
{
	const uint32_t address = machine.get_argument(index);
	return address == 0 ? std::string() : machine.read_text(address);
}

void Arguments::set_float(uint32_t index, float value)
{
	machine.write_u32(machine.get_argument(index), std::bit_cast<uint32_t>(value));
}

Program::Program(formats::LibraryImage image, Host& host) : host(host), machine(std::move(image))
{
	if (machine.call(get_export("GetSIVersion"), {}) != library_version) throw ScriptError("The mission was made for another version of the game");
}

Program::~Program() = default;

uint32_t Program::get_export(const std::string& name) const
{
	const std::map<std::string, uint32_t>& exports = machine.get_image().exports;
	const auto function = exports.find(name);
	if (function == exports.end()) throw ScriptError("The mission's library has no function " + name);
	return function->second;
}

uint32_t Program::add_table(std::span<const uint32_t> entries)
{
	const uint32_t table = machine.allocate(uint32_t(entries.size()) * 4);
	for (std::size_t i = 0; i < entries.size(); i++) machine.write_u32(table + uint32_t(i) * 4, entries[i]);
	return table;
}

// the object whose functions are what the mission can ask of the game
uint32_t Program::add_host()
{
	std::vector<uint32_t> table;
	// they load and save variables, which the memory of the machine does
	const uint32_t ignore = machine.add_function([](Machine& caller) { caller.return_value(0, 2); });
	const uint32_t ignore_name = machine.add_function([](Machine& caller) { caller.return_value(0, 3); });
	table.assign(first_function_index, ignore);
	constexpr std::size_t make_variable = 0x74 / 4;
	constexpr std::size_t register_member = 0x80 / 4;
	constexpr std::size_t unregister_member = 0x84 / 4;
	table[make_variable] = machine.add_function([this](Machine& caller) { caller.return_value(add_variable(caller.read_text(caller.get_argument(1))), 2); });
	table[register_member] = table[unregister_member] = ignore_name;
	for (const FunctionInfo& function : functions) table.push_back(machine.add_function([this, &function](Machine&) { call_host(function); }));
	const uint32_t object = machine.allocate(object_size);
	machine.write_u32(object, add_table(table));
	return object;
}

// what starts actions and has the rules
uint32_t Program::add_entity()
{
	action_functions = add_table(std::array{machine.add_function([this](Machine& caller)
	{
		Action& action = get_action(caller.get_object());
		if (action.steps.size() >= max_step_count) throw ScriptError("The mission has an action with too many steps");
		action.steps.push_back(caller.get_argument(0));
		caller.return_value(0, 1);
	})});
	const uint32_t start_action = machine.add_function([this](Machine& caller)
	{
		if (actions.size() >= max_action_count) throw ScriptError("The mission does too much at once");
		const uint32_t object = caller.allocate(object_size);
		caller.write_u32(object, action_functions);
		actions.push_back({.object = object});
		caller.return_value(object, 1);
	});
	const uint32_t finish_rule = machine.add_function([this](Machine& caller)
	{
		const auto rule = rule_indices.find(caller.get_object());
		if (rule == rule_indices.end()) throw ScriptError("The mission uses a rule that doesn't exist");
		rules[rule->second].is_done = true;
		caller.return_value(0, 0);
	});
	rule_functions = add_table(std::array{finish_rule});
	const uint32_t add_rule = machine.add_function([this](Machine& caller)
	{
		const uint32_t object = caller.allocate(object_size);
		caller.write_u32(object, rule_functions);
		rule_indices[object] = rules.size();
		rules.push_back({.object = object, .condition = caller.get_argument(0), .action = caller.get_argument(1)});
		caller.return_value(object, 3);
	});
	const uint32_t remove_rule = machine.add_function([](Machine& caller) { caller.return_value(0, 1); });
	const uint32_t rule_maker = machine.allocate(object_size);
	machine.write_u32(rule_maker, add_table(std::array{remove_rule, add_rule, remove_rule}));
	const uint32_t entity = machine.allocate(object_size);
	machine.write_u32(entity, add_table(std::array{start_action}));
	machine.write_u32(entity + rule_maker_offset, rule_maker);
	return entity;
}

uint32_t Program::add_variable(const std::string& kind)
{
	const std::map<std::string, VariableKind, std::less<>> kinds{{"cHotInt", VariableKind::Hot}, {"cHotFloat", VariableKind::Hot}, {"cDirtyInt", VariableKind::Dirty}, {"cPeriodicInt", VariableKind::Periodic}, {"cTimerInt", VariableKind::Timer}};
	const auto found = kinds.find(kind);
	if (found == kinds.end()) throw ScriptError("The mission has a variable of the unknown kind " + kind);
	if (variables.size() >= max_variable_count) throw ScriptError("The mission has too many variables");
	if (variable_functions == 0)
	{
		const auto add = [&](Machine::Function function) { return machine.add_function(std::move(function)); };
		const uint32_t nothing = add([](Machine& caller) { caller.return_value(0, 0); });
		variable_functions = add_table(std::array{
			nothing,
			// a rule depends on it
			add([this](Machine& caller)
			{
				const auto rule = rule_indices.find(caller.get_argument(0));
				if (rule == rule_indices.end()) throw ScriptError("The mission uses a rule that doesn't exist");
				Variable& variable = get_variable(caller.get_object());
				if (!std::ranges::contains(variable.rules, rule->second)) variable.rules.push_back(rule->second);
				caller.return_value(0, 1);
			}),
			// and doesn't anymore, when the library is unloaded
			add([](Machine& caller) { caller.return_value(0, 1); }),
			add([this](Machine& caller)
			{
				const Variable& variable = get_variable(caller.get_object());
				caller.return_value(variable.is_dirty || variable.kind == VariableKind::Dirty ? 1 : 0, 0);
			}),
			// its value is about to change
			add([this](Machine& caller)
			{
				set_dirty(get_variable(caller.get_object()));
				caller.return_value(0, 0);
			}),
			nothing,
			add([this](Machine& caller)
			{
				const float seconds = read_seconds(caller);
				set_time(get_variable(caller.get_object()), seconds);
				caller.return_value(0, 1);
			}),
			add([this](Machine& caller)
			{
				get_variable(caller.get_object()).is_running = false;
				caller.return_value(0, 0);
			}),
			nothing,
			nothing,
			// the time that is left
			add([this](Machine& caller)
			{
				const Variable& variable = get_variable(caller.get_object());
				caller.return_float(variable.is_running ? variable.seconds_left : 0.0f, 0);
			})});
	}
	const uint32_t object = machine.allocate(variable_size);
	machine.write_u32(object, variable_functions);
	variable_indices[object] = variables.size();
	variables.push_back({.object = object, .kind = found->second});
	return object;
}

Program::Variable& Program::get_variable(uint32_t object)
{
	const auto variable = variable_indices.find(object);
	if (variable == variable_indices.end()) throw ScriptError("The mission uses a variable that doesn't exist");
	return variables[variable->second];
}

Program::Action& Program::get_action(uint32_t object)
{
	const auto action = std::ranges::find(actions, object, &Action::object);
	if (action == actions.end()) throw ScriptError("The mission uses an action that doesn't exist");
	return *action;
}

void Program::call_host(const FunctionInfo& function)
{
	const uint32_t argument_count = uint32_t(function.arguments.size());
	// these are about the action that calls them
	if (argument_count > 0 && function.arguments.back() == 'r')
	{
		Action& action = get_action(machine.get_argument(argument_count - 1));
		if (function.name == "DoDelay") action.seconds_to_wait = read_seconds(machine);
		else if (function.name == "DoDelayUntilCinematicTime") action.cinematic_time = read_seconds(machine);
		else if (function.name == "DoDelayUntilCinematicFinished") action.waits_for_cinematic = true;
		machine.return_value(0, argument_count);
		return;
	}
	if (function.name.empty()) throw ScriptError("The mission uses a function that isn't known");
	Arguments arguments(machine);
	const double result = host.call(function, arguments);
	if (function.result == 'f') machine.return_float(float(result), argument_count);
	else machine.return_value(function.result == 'v' ? 0 : uint32_t(int32_t(result)), argument_count);
}

void Program::start()
{
	const uint32_t host_object = add_host();
	const uint32_t entity = add_entity();
	script = machine.call(get_export("Attach"), {host_object, entity, 0});
	machine.call(get_export("DoInitialization"), {script});
}

void Program::run_opening_action()
{
	const std::map<std::string, uint32_t>& exports = machine.get_image().exports;
	if (const auto action = exports.find("Script_PreScenInfoPanelHook"); action != exports.end()) machine.call(action->second, {script});
}

void Program::set_dirty(Variable& variable)
{
	variable.is_dirty = true;
}

void Program::set_time(Variable& variable, float seconds)
{
	variable.seconds_left = seconds;
	variable.is_running = seconds > 0.0f;
	if (machine.read_u32(variable.object + value_offset) != 0) set_dirty(variable);
	machine.write_u32(variable.object + value_offset, 0);
}

void Program::update_variables(float seconds)
{
	for (Variable& variable : variables)
	{
		if (!variable.is_running) continue;
		variable.seconds_left -= seconds;
		if (variable.seconds_left > 0.0f) continue;
		if (variable.kind == VariableKind::Periodic)
		{
			const float period = machine.read_float(variable.object + period_offset);
			// not faster than the game
			variable.seconds_left = period > 0.0f ? std::max(variable.seconds_left + period, 0.0f) : 0.0f;
			variable.is_running = period > 0.0f;
		}
		else variable.is_running = false;
		machine.write_u32(variable.object + value_offset, 1);
		set_dirty(variable);
	}
}

void Program::check_rules()
{
	std::vector<bool> is_due(rules.size(), false);
	for (Variable& variable : variables)
	{
		if (!variable.is_dirty && variable.kind != VariableKind::Dirty) continue;
		for (const std::size_t rule : variable.rules) is_due[rule] = true;
		// what changes from here on is looked at in the next tick
		variable.is_dirty = false;
	}
	for (std::size_t i = 0; i < is_due.size(); i++)
	{
		if (!is_due[i] || rules[i].is_done) continue;
		if ((machine.call(rules[i].condition, {script}) & 0xffu) != 0) machine.call(rules[i].action, {script});
	}
	// whatever waited for a time has seen that it is over
	for (Variable& variable : variables)
	{
		if ((variable.kind == VariableKind::Timer || variable.kind == VariableKind::Periodic) && !variable.is_dirty) machine.write_u32(variable.object + value_offset, 0);
	}
}

bool Program::is_waiting(Action& action, float seconds) const
{
	if (action.seconds_to_wait > 0.0f)
	{
		action.seconds_to_wait -= seconds;
		if (action.seconds_to_wait > 0.0f) return true;
	}
	if (action.cinematic_time && !host.is_cinematic_finished() && !host.has_cinematic_reached(*action.cinematic_time)) return true;
	action.cinematic_time.reset();
	if (action.waits_for_cinematic && !host.is_cinematic_finished()) return true;
	action.waits_for_cinematic = false;
	return false;
}

void Program::run_actions(float seconds)
{
	// those that start meanwhile are at the end
	for (std::size_t i = 0; i < actions.size(); i++)
	{
		if (is_waiting(actions[i], seconds)) continue;
		while (actions[i].next_step < actions[i].steps.size())
		{
			const uint32_t step = actions[i].steps[actions[i].next_step++];
			machine.call(step, {script, actions[i].object});
			if (is_waiting(actions[i], 0.0f)) break;
		}
	}
	std::erase_if(actions, [](const Action& action) { return action.next_step >= action.steps.size(); });
}

void Program::tick(float seconds)
{
	update_variables(seconds);
	check_rules();
	run_actions(seconds);
}

uint64_t Program::get_hash() const
{
	uint64_t hash = machine.get_hash();
	const auto add = [&](uint64_t value) { hash = (hash ^ value) * 0x100000001b3u; };
	for (const Variable& variable : variables)
	{
		add(std::bit_cast<uint32_t>(variable.seconds_left));
		add(uint64_t(variable.is_dirty) << 1u | uint64_t(variable.is_running));
	}
	for (const Rule& rule : rules) add(rule.is_done);
	for (const Action& action : actions)
	{
		for (const uint64_t value : {uint64_t(action.object), uint64_t(action.next_step), uint64_t(std::bit_cast<uint32_t>(action.seconds_to_wait)), uint64_t(action.waits_for_cinematic)}) add(value);
	}
	return hash;
}
} // namespace script
