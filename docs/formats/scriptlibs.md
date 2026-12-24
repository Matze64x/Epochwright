# Mission libraries of Empire Earth II

`scriptlibs/<mission>.dll`: the script of a mission, compiled to 32-bit code (`LibraryImage`). They import only `KERNEL32.dll`, for the C runtime, of which only the
functions that give out memory are ever needed. Exports:

| Name | |
| --- | --- |
| `GetSIVersion()` | 0x7a, the version of the interface |
| `Attach(host, entity, 0)` | makes the script's variables and rules, and returns the script |
| `DoInitialization(script)` | what the mission starts with |
| `Script_PreScenInfoPanelHook(script)` | an action after the opening cinematic, not in all of them |
| `Script_<action>(script)` | starts an action, by giving the entity its steps |
| `Script_<action>_step_<n>(script, action)` | a step of it |

These are called with the arguments on the stack, which the caller removes. Everything else is an object whose first number is the address of a table of functions; the object is in
`ecx`, and the function removes its arguments.

- The host's table has functions for variables up to offset 0x84: 0x74 makes one from its name and kind, 0x80 and 0x84 name plain members of the script, and the others load and
  save. From 0x88 on it has what is in the game's documentation, `Scripting Docs/EE2 SCRIPTING.doc`, see `src/script/functions.hpp`. Functions that make an action wait
  get the action as an additional last argument.
- The entity's first function starts an action (its name is the argument) and returns it; the action's first function adds a step. At offset 0x18 the entity has the object that makes
  rules: function 1 takes a condition, an action and a name, and returns the rule, whose function 0 ends it.
- A variable has its value at offset 0x18. Functions: 1 and 2 add and remove a rule that depends on it, 3 tells whether it has changed, 4 says that it changes, 6 sets its time and 7
  stops it. `cHotInt` and `cHotFloat` are plain, `cDirtyInt` always counts as changed, `cTimerInt` becomes 1 for a moment when its time is over, and `cPeriodicInt` again and
  again, with its period at offset 0x30.

A rule is looked at when a variable that it depends on has changed. The condition itself notes that a rule that applies only once has done so.
