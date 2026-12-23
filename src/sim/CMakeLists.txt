add_library(sim STATIC
	behavior.cpp
	command.hpp
	commands.cpp
	fixed.hpp
	flight.cpp
	formation.cpp
	formation.hpp
	gates.cpp
	hash.hpp
	movement.cpp
	nav_grid.cpp
	nav_grid.hpp
	path_search.cpp
	path_search.hpp
	powers.cpp
	replay.cpp
	replay.hpp
	rules.hpp
	script.cpp
	script.hpp
	turn.hpp
	world.cpp
	world.hpp
)
target_include_directories(sim PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(sim PRIVATE engine_options)
