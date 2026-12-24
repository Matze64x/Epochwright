add_library(ai STATIC
	air_force.cpp
	computer_player.cpp
	computer_player.hpp
	town_walls.cpp
)
target_include_directories(ai PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(ai PUBLIC sim PRIVATE engine_options)
