add_library(sim STATIC
	behavior.cpp
	bridges.cpp
	command.hpp
	commands.cpp
	crowns.cpp
	fixed.hpp
	flight.cpp
	formation.cpp
	formation.hpp
	gates.cpp
	hash.hpp
	mission.cpp
	mission.hpp
	movement.cpp
	nav_grid.cpp
	nav_grid.hpp
	orders.cpp
	path_search.cpp
	path_search.hpp
	powers.cpp
	replay.cpp
	replay.hpp
	rules.hpp
	script.cpp
	script.hpp
	statistics.cpp
	territory.cpp
	trade.cpp
	turn.hpp
	world.cpp
	world.hpp
)
target_include_directories(sim PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(sim PRIVATE engine_options)
