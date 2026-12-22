add_library(sim STATIC
	command.hpp
	fixed.hpp
	formation.cpp
	formation.hpp
	hash.hpp
	nav_grid.cpp
	nav_grid.hpp
	path_search.cpp
	path_search.hpp
	replay.cpp
	replay.hpp
	world.cpp
	world.hpp
)
target_include_directories(sim PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(sim PRIVATE engine_options)
